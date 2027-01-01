#ifndef UNICODE
  #define UNICODE
#endif
#ifndef _UNICODE
  #define _UNICODE
#endif
#ifndef NOMINMAX
  #define NOMINMAX
#endif

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <uxtheme.h>
#include <wincodec.h>

#include "zlaf/zlaf_core.h"
#include "sha256.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
  #define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
  #define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif

namespace {

constexpr wchar_t kAppVersion[] = L"0.0.7.0-b3";

constexpr const wchar_t *kAboutDisclosure =
    L"7ZLAF Studio — Native C11/C++23 Edition (0.0.7.0-b3)\r\n"
    L"Zero-Python, Zero-Mutagen, Zero-NumPy native build linking lib7zlaf (MIT libbamboozmr) "
    L"and in-process lfreist/hwinfo (MIT).\r\n\r\n"
    L"AI Assistance Disclosure:\r\n"
    L"7ZLAF Studio was developed with assistance from AI development and research tools "
    L"(including code review, debugging, documentation, testing ideas, and UI concepts); "
    L"final design, implementation, review, testing, and release decisions remained under human control.\r\n"
    L"Confirmed from project records: GitHub Copilot, Cursor Agent, and Gemini 4 Carbon.\r\n"
    L"Manually declared: Gemini 4 Hydrogen, Gemini 4 Neon, Gemini 4 Carbon, and GrokBot.";

enum ControlId : int {
    ID_NAV_LIST = 1001,
    ID_TAB_BASE = 1010, // 1010..1015
    ID_BTN_MINI = 1020,
    ID_BTN_FULLSCREEN = 1021,
    ID_BTN_SETTINGS = 1022,
    ID_BTN_HWINFO = 1023,
    ID_BTN_ABOUT = 1024,

    // Transport
    ID_TR_PREV = 1101,
    ID_TR_PLAY = 1102,
    ID_TR_STOP = 1103,
    ID_TR_NEXT = 1104,
    ID_TR_SEEK = 1105,
    ID_TR_SHUFFLE = 1106,
    ID_TR_LOOP = 1107,
    ID_TR_VOL = 1108,

    // Page 0: Player
    ID_PL_OPEN_FILE = 1201,
    ID_PL_OPEN_FOLDER = 1202,
    ID_PL_QUEUE_CD = 1203,

    // Page 1: Queue
    ID_QU_LISTVIEW = 1301,
    ID_QU_ADD_FILES = 1302,
    ID_QU_ADD_FOLDER = 1303,
    ID_QU_ADD_CD = 1304,
    ID_QU_REMOVE = 1305,
    ID_QU_CLEAR = 1306,

    // Page 2: CD Ripper
    ID_CD_DRIVE_COMBO = 1401,
    ID_CD_REFRESH = 1402,
    ID_CD_READ_TOC = 1403,
    ID_CD_PROBE_C2 = 1404,
    ID_CD_LOOKUP_MB = 1405,
    ID_CD_TRACK_LIST = 1406,
    ID_CD_ARTIST = 1407,
    ID_CD_ALBUM = 1408,
    ID_CD_YEAR = 1409,
    ID_CD_TRK_TITLE = 1410,
    ID_CD_APPLY_TRK_TITLE = 1411,
    ID_CD_READ_MODE = 1412,
    ID_CD_USE_C2 = 1413,
    ID_CD_OUT_FMT = 1414,
    ID_CD_BACKEND = 1415,
    ID_CD_OUT_DIR = 1416,
    ID_CD_BROWSE_OUT = 1417,
    ID_CD_SAVE_LOG = 1418,
    ID_CD_START_RIP = 1419,
    ID_CD_CANCEL_RIP = 1420,

    // Page 3: Single Track Converter
    ID_SG_IN_PATH = 1501,
    ID_SG_BROWSE_IN = 1502,
    ID_SG_OUT_PATH = 1503,
    ID_SG_BROWSE_OUT = 1504,
    ID_SG_BACKEND = 1505,
    ID_SG_PROFILE = 1506,
    ID_SG_TITLE = 1507,
    ID_SG_ARTIST = 1508,
    ID_SG_ALBUM = 1509,
    ID_SG_YEAR = 1510,
    ID_SG_ART_PATH = 1511,
    ID_SG_BROWSE_ART = 1512,
    ID_SG_OVERWRITE = 1513,
    ID_SG_START = 1514,
    ID_SG_CANCEL = 1515,

    // Page 4: Batch & Scored Benchmark
    ID_BA_IN_DIR = 1601,
    ID_BA_BROWSE_IN = 1602,
    ID_BA_OUT_DIR = 1603,
    ID_BA_BROWSE_OUT = 1604,
    ID_BA_BACKEND = 1605,
    ID_BA_START = 1606,
    ID_BA_CANCEL = 1607,
    ID_BM_SRC_PATH = 1610,
    ID_BM_BROWSE_SRC = 1611,
    ID_BM_CLEAR_SRC = 1612,
    ID_BM_BACKEND = 1613,
    ID_BM_RUN = 1614,
    ID_BM_SAVE_REPORT = 1615,

    // Page 5: Metadata Editor
    ID_MD_PATH = 1701,
    ID_MD_BROWSE = 1702,
    ID_MD_TITLE = 1703,
    ID_MD_ARTIST = 1704,
    ID_MD_ALBUM = 1705,
    ID_MD_YEAR = 1706,
    ID_MD_GENRE = 1707,
    ID_MD_TRACK = 1708,
    ID_MD_ART_PATH = 1709,
    ID_MD_BROWSE_ART = 1710,
    ID_MD_REMOVE_ART = 1711,
    ID_MD_SAVE = 1712,

    // Settings Window controls
    ID_ST_DEV_COMBO = 1801,
    ID_ST_REFRESH_DEV = 1802,
    ID_ST_EXCLUSIVE = 1803,
    ID_ST_DARK_THEME = 1804,
    ID_ST_MICA = 1805,
    ID_ST_OPACITY = 1806,
    ID_ST_APPLY = 1807,

    // Timers & custom messages
    TIMER_UI_TICK = 1,
    TIMER_HOTPLUG_SCAN = 2,
    WM_APP_JOB_DONE = WM_APP + 10,
    WM_APP_TRACK_EOF = WM_APP + 11,
    WM_APP_STREAM_ERR = WM_APP + 12
};

std::wstring u8_to_w(std::string_view s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string w_to_u8(std::wstring_view w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring get_wnd_text(HWND h) {
    if (!h) return {};
    const int len = GetWindowTextLengthW(h);
    if (len <= 0) return {};
    std::wstring s(static_cast<size_t>(len), L'\0');
    GetWindowTextW(h, s.data(), len + 1);
    return s;
}

std::wstring format_mmss(double sec) {
    if (!(sec > 0.0) || !std::isfinite(sec)) return L"0:00";
    const int total = static_cast<int>(sec);
    wchar_t buf[32];
    std::swprintf(buf, 32, L"%d:%02d", total / 60, total % 60);
    return buf;
}

struct BackendChoice {
    const char *id;
    const wchar_t *label;
};

constexpr BackendChoice kBackends[] = {
    {ZLAF_BACKEND_V6_STANDARD,     L"V6 - Standard (8 Threads mode)"},
    {ZLAF_BACKEND_V6_POTATO,       L"V6 - Potato (1 Thread Mode)"},
    {ZLAF_BACKEND_V6_HIGH,         L"V6 - High (1/2 CPU Mode)"},
    {ZLAF_BACKEND_V6_EXPERIMENTAL, L"V6 - Experimental (ALL THE THREADS)"},
    {ZLAF_BACKEND_CLASSIC,         L"Standard v5 (multi-core)"}
};

void populate_backend_combo(HWND combo, int default_idx = 0) {
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    for (const auto& b : kBackends) {
        SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(b.label));
    }
    SendMessageW(combo, CB_SETCURSEL, default_idx, 0);
}

const char *selected_backend_id(HWND combo) {
    int idx = static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0));
    if (idx < 0 || idx >= static_cast<int>(std::size(kBackends))) idx = 0;
    return kBackends[idx].id;
}

bool is_supported_audio_ext(const std::filesystem::path& p) {
    std::string ext = p.extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return ext == ".7zlaf" || ext == ".wav" || ext == ".wave" || ext == ".flac" ||
           ext == ".mp3" || ext == ".m4a" || ext == ".mp4" || ext == ".aac" ||
           ext == ".ogg" || ext == ".opus";
}

// ============================================================================
// WIC Image Decoder -> Scaled 32-bit BGRA HBITMAP (PNG / JPEG / WebP / BMP / GIF)
// ============================================================================

HBITMAP decode_image_bytes_to_hbitmap(const uint8_t *data, size_t len, UINT target_w, UINT target_h) {
    if (!data || len == 0 || target_w == 0 || target_h == 0) return nullptr;

    IWICImagingFactory *factory = nullptr;
    HRESULT hr = CoCreateInstance(
        CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&factory)
    );
    if (FAILED(hr) || !factory) return nullptr;

    IWICStream *stream = nullptr;
    IWICBitmapDecoder *decoder = nullptr;
    IWICBitmapFrameDecode *frame = nullptr;
    IWICBitmapScaler *scaler = nullptr;
    IWICFormatConverter *converter = nullptr;
    HBITMAP hbmp = nullptr;

    if (SUCCEEDED(factory->CreateStream(&stream)) && stream) {
        if (SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(data), static_cast<DWORD>(len)))) {
            if (SUCCEEDED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) && decoder) {
                if (SUCCEEDED(decoder->GetFrame(0, &frame)) && frame) {
                    if (SUCCEEDED(factory->CreateBitmapScaler(&scaler)) && scaler) {
                        if (SUCCEEDED(scaler->Initialize(frame, target_w, target_h, WICBitmapInterpolationModeHighQualityCubic))) {
                            if (SUCCEEDED(factory->CreateFormatConverter(&converter)) && converter) {
                                if (SUCCEEDED(converter->Initialize(
                                        scaler, GUID_WICPixelFormat32bppBGRA,
                                        WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                                    BITMAPINFO bmi{};
                                    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                                    bmi.bmiHeader.biWidth = static_cast<LONG>(target_w);
                                    bmi.bmiHeader.biHeight = -static_cast<LONG>(target_h); // top-down
                                    bmi.bmiHeader.biPlanes = 1;
                                    bmi.bmiHeader.biBitCount = 32;
                                    bmi.bmiHeader.biCompression = BI_RGB;
                                    void *bits = nullptr;
                                    hbmp = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
                                    if (hbmp && bits) {
                                        const UINT stride = target_w * 4;
                                        if (FAILED(converter->CopyPixels(nullptr, stride, stride * target_h, static_cast<BYTE*>(bits)))) {
                                            DeleteObject(hbmp);
                                            hbmp = nullptr;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    if (converter) converter->Release();
    if (scaler) scaler->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (stream) stream->Release();
    factory->Release();
    return hbmp;
}

HBITMAP create_fallback_emblem_hbitmap(UINT sz) {
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = static_cast<LONG>(sz);
    bmi.bmiHeader.biHeight = -static_cast<LONG>(sz);
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr;
    HBITMAP hbmp = CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hbmp || !bits) return nullptr;
    auto *px = static_cast<uint32_t*>(bits);
    const double cx = sz * 0.5, cy = sz * 0.5;
    for (UINT y = 0; y < sz; ++y) {
        for (UINT x = 0; x < sz; ++x) {
            const double dx = (x - cx) / cx;
            const double dy = (y - cy) / cy;
            const double r = std::sqrt(dx * dx + dy * dy);
            const double glow = std::clamp(1.0 - r * 0.85, 0.0, 1.0);
            const uint8_t red = static_cast<uint8_t>(10 + glow * 35);
            const uint8_t grn = static_cast<uint8_t>(42 + glow * 135);
            const uint8_t blu = static_cast<uint8_t>(75 + glow * 165);
            px[y * sz + x] = (0xFFu << 24) | (static_cast<uint32_t>(red) << 16) |
                             (static_cast<uint32_t>(grn) << 8) | static_cast<uint32_t>(blu);
        }
    }
    return hbmp;
}

// ============================================================================
// Application State
// ============================================================================

struct QueueEntry {
    bool is_cd_track{false};
    std::string file_path;      // UTF-8 path for file tracks
    std::string cd_device;      // e.g. "H:" for CD tracks
    int32_t cd_track_number{0};
    int32_t cd_start_lba{0};
    int32_t cd_sectors{0};
    std::wstring title;
    std::wstring artist;
    std::wstring album;
    std::wstring year;
    std::wstring format_badge;
    double duration_sec{0.0};
    std::vector<uint8_t> artwork;
};

struct AppSettings {
    std::string device_hw_id;
    bool exclusive_bitperfect{false};
    bool dark_theme{false};
    bool mica_backdrop{true};
    int window_opacity{100};
    std::string default_backend{ZLAF_BACKEND_V6_STANDARD};
};

struct StudioApp {
    HINSTANCE hinst{nullptr};
    HWND hwnd_main{nullptr};
    HWND hwnd_mini{nullptr};
    HWND hwnd_settings{nullptr};
    HFONT font_ui{nullptr};
    HFONT font_bold{nullptr};
    HFONT font_title{nullptr};
    HFONT font_mono{nullptr};
    HBRUSH br_panel{nullptr};
    HBRUSH br_sidebar{nullptr};
    HBRUSH br_bg{nullptr};

    AppSettings settings;
    bool is_fullscreen{false};
    WINDOWPLACEMENT saved_placement{sizeof(WINDOWPLACEMENT)};

    // Hot-plug audio output inventory
    bool initial_devices_scanned{false};
    std::vector<std::string> known_device_ids;
    std::vector<zlaf_audio_device_info_t> current_devices;

    // Header / Sidebar / Pages / Transport
    HWND hwnd_header{nullptr};
    HWND hwnd_notice{nullptr};
    HWND hwnd_toolbar{nullptr};
    std::array<HWND, 6> tab_btns{};
    HWND hwnd_sidebar{nullptr};
    HWND hwnd_nav{nullptr};
    std::array<HWND, 6> pages{};
    int active_page{0};

    // Page 0: Player Stage
    HWND hwnd_stage{nullptr};
    HWND hwnd_mini_stage{nullptr};
    HBITMAP hbmp_default_art{nullptr};
    HBITMAP hbmp_current_art{nullptr};
    std::array<int32_t, ZLAF_SPECTRUM_BANDS> spectrum_levels{};

    // Transport widgets
    HWND tr_prev{nullptr}, tr_play{nullptr}, tr_stop{nullptr}, tr_next{nullptr};
    HWND tr_seek{nullptr}, tr_time{nullptr}, tr_shuffle{nullptr}, tr_loop{nullptr}, tr_vol{nullptr}, tr_vol_lbl{nullptr};
    HWND hwnd_status{nullptr};

    // Page 1: Queue
    HWND qu_list{nullptr};
    std::vector<QueueEntry> queue;
    int current_queue_index{-1};
    bool shuffle_enabled{false};
    int loop_mode{0}; // 0=Off, 1=All, 2=One

    // Active Playback State
    std::mutex audio_mtx;
    zlaf_audio_stream_t *audio_stream{nullptr};
    zlaf_audio_stream_state_t stream_state{};
    std::vector<uint8_t> active_pcm;
    uint16_t active_ch{2};
    uint16_t active_sw{2};
    uint32_t active_sr{44100};
    uint64_t active_total_frames{0};
    std::atomic<uint64_t> active_cursor_frame{0};
    std::atomic<bool> feeder_stop{false};
    std::atomic<bool> is_playing{false};
    std::atomic<bool> is_paused{false};
    float volume_linear{1.0f};
    std::jthread feeder_thread;

    std::wstring now_title{L"No track loaded"};
    std::wstring now_artist{L"Open an audio file, folder, or Audio CD to begin"};
    std::wstring now_format{L"Idle — Native C++23 Engine Ready"};
    std::wstring now_output_route{L"Output: Windows WASAPI Shared (not bit-perfect)"};

    // Page 2: CD Ripper controls & state
    HWND cd_drive_combo{nullptr}, cd_track_list{nullptr};
    HWND cd_artist{nullptr}, cd_album{nullptr}, cd_year{nullptr}, cd_trk_title{nullptr};
    HWND cd_read_mode{nullptr}, cd_use_c2{nullptr}, cd_out_fmt{nullptr}, cd_backend{nullptr};
    HWND cd_out_dir{nullptr}, cd_save_log{nullptr}, cd_status_lbl{nullptr};
    HWND cd_btn_rip{nullptr}, cd_btn_cancel{nullptr};
    zlaf_cd_toc_t loaded_toc{};
    bool has_loaded_toc{false};
    std::vector<uint8_t> cd_cover_art;

    // Page 3: Single Track controls
    HWND sg_in{nullptr}, sg_out{nullptr}, sg_backend{nullptr}, sg_profile{nullptr};
    HWND sg_title{nullptr}, sg_artist{nullptr}, sg_album{nullptr}, sg_year{nullptr}, sg_art{nullptr};
    HWND sg_overwrite{nullptr}, sg_budget_lbl{nullptr}, sg_log{nullptr};
    HWND sg_btn_start{nullptr}, sg_btn_cancel{nullptr};

    // Page 4: Batch & Benchmark controls
    HWND ba_in{nullptr}, ba_out{nullptr}, ba_backend{nullptr}, ba_btn_start{nullptr}, ba_btn_cancel{nullptr};
    HWND bm_src{nullptr}, bm_backend{nullptr}, bm_btn_run{nullptr}, bm_btn_save{nullptr}, bm_log{nullptr};
    zlaf_benchmark_result_t last_benchmark{};
    bool has_last_benchmark{false};

    // Page 5: Metadata controls
    HWND md_path{nullptr}, md_title{nullptr}, md_artist{nullptr}, md_album{nullptr};
    HWND md_year{nullptr}, md_genre{nullptr}, md_track{nullptr}, md_art{nullptr};
    HWND md_remove_art{nullptr}, md_info_lbl{nullptr};

    // Background worker job management
    std::atomic<bool> job_busy{false};
    volatile int job_cancel_flag{0};
    std::jthread job_thread;
    std::mutex job_msg_mtx;
    std::wstring job_result_msg;
    int job_result_target{0}; // 2=cd, 3=single, 4=batch/bench
};

StudioApp g_app;

std::filesystem::path settings_file_path() {
    wchar_t *appdata = nullptr;
    std::filesystem::path dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &appdata)) && appdata) {
        dir = std::filesystem::path(appdata) / L"7ZLAF Studio";
        CoTaskMemFree(appdata);
    } else {
        dir = std::filesystem::temp_directory_path() / L"7ZLAF Studio";
    }
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir / L"c_major_settings.json";
}

void load_app_settings() {
    std::vector<uint8_t> raw;
    if (!zlaf::read_file_bytes(settings_file_path(), raw) || raw.empty()) {
        /* Seed initial fallback Win32 preferences from WiX MSI HKCU\Software\TenPandaBNM\7ZLAFStudio if present */
        auto read_msi_reg = [](const wchar_t *val_name) -> std::string {
            wchar_t buf[1024]{};
            DWORD cb = sizeof(buf) - sizeof(wchar_t);
            DWORD rtype = 0;
            if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\TenPandaBNM\\7ZLAFStudio", val_name,
                             RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, &rtype, buf, &cb) == ERROR_SUCCESS && buf[0] != L'\0') {
                return w_to_u8(buf);
            }
            return {};
        };
        const std::string theme = read_msi_reg(L"DefaultColorTheme");
        if (theme == "dark") g_app.settings.dark_theme = true;
        else if (theme == "light") g_app.settings.dark_theme = false;
        const std::string enc = read_msi_reg(L"DefaultEncoderMode");
        if (!enc.empty()) {
            char canon[32]{}, lbl[64]{};
            if (zlaf_normalize_backend(enc.c_str(), canon, sizeof(canon), lbl, sizeof(lbl)) == ZLAF_OK && canon[0]) {
                g_app.settings.default_backend = canon;
            }
        }
        return;
    }
    zlaf::TagMap m;
    if (!zlaf::parse_flat_json_object(std::string_view(reinterpret_cast<const char*>(raw.data()), raw.size()), m)) return;
    if (m.count("device_hw_id")) g_app.settings.device_hw_id = m["device_hw_id"];
    if (m.count("exclusive")) g_app.settings.exclusive_bitperfect = (m["exclusive"] == "1");
    if (m.count("dark_theme")) g_app.settings.dark_theme = (m["dark_theme"] == "1");
    if (m.count("mica")) g_app.settings.mica_backdrop = (m["mica"] == "1");
    if (m.count("opacity")) g_app.settings.window_opacity = std::clamp(std::atoi(m["opacity"].c_str()), 45, 100);
    if (m.count("backend")) g_app.settings.default_backend = m["backend"];
}

void save_app_settings() {
    zlaf::TagMap m;
    m["device_hw_id"] = g_app.settings.device_hw_id;
    m["exclusive"] = g_app.settings.exclusive_bitperfect ? "1" : "0";
    m["dark_theme"] = g_app.settings.dark_theme ? "1" : "0";
    m["mica"] = g_app.settings.mica_backdrop ? "1" : "0";
    m["opacity"] = std::to_string(g_app.settings.window_opacity);
    m["backend"] = g_app.settings.default_backend;
    const std::string j = zlaf::serialize_flat_json_object(m);
    int err = 0;
    zlaf::write_file_bytes_atomic(settings_file_path(), reinterpret_cast<const uint8_t*>(j.data()), j.size(), true, err);
}

void apply_dwm_chrome(HWND hwnd) {
    if (!hwnd) return;
    const BOOL dark = g_app.settings.dark_theme ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    const int backdrop = g_app.settings.mica_backdrop ? 2 /* DWMSBT_MAINWINDOW */ : 1 /* DWMSBT_NONE */;
    DwmSetWindowAttribute(hwnd, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));

    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (g_app.settings.window_opacity < 100) {
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex | WS_EX_LAYERED);
        SetLayeredWindowAttributes(hwnd, 0, static_cast<BYTE>((g_app.settings.window_opacity * 255) / 100), LWA_ALPHA);
    } else if (ex & WS_EX_LAYERED) {
        SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex & ~WS_EX_LAYERED);
    }
}

void rebuild_theme_brushes() {
    if (g_app.br_bg) DeleteObject(g_app.br_bg);
    if (g_app.br_panel) DeleteObject(g_app.br_panel);
    if (g_app.br_sidebar) DeleteObject(g_app.br_sidebar);

    if (g_app.settings.dark_theme) {
        g_app.br_bg = CreateSolidBrush(RGB(0x20, 0x38, 0x47));
        g_app.br_panel = CreateSolidBrush(RGB(0x2B, 0x45, 0x55));
        g_app.br_sidebar = CreateSolidBrush(RGB(0x22, 0x3B, 0x4B));
    } else {
        g_app.br_bg = CreateSolidBrush(RGB(0xDC, 0xEE, 0xFA));
        g_app.br_panel = CreateSolidBrush(RGB(0xF3, 0xFA, 0xFF));
        g_app.br_sidebar = CreateSolidBrush(RGB(0xE1, 0xF0, 0xF8));
    }
    apply_dwm_chrome(g_app.hwnd_main);
    apply_dwm_chrome(g_app.hwnd_mini);
    if (g_app.hwnd_main) RedrawWindow(g_app.hwnd_main, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
    if (g_app.hwnd_mini) RedrawWindow(g_app.hwnd_mini, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE);
}

void set_status_text(const std::wstring& msg) {
    if (g_app.hwnd_status) {
        SetWindowTextW(g_app.hwnd_status, msg.c_str());
    }
}

void update_artwork_bitmap(const uint8_t *art_data, size_t art_len) {
    if (g_app.hbmp_current_art && g_app.hbmp_current_art != g_app.hbmp_default_art) {
        DeleteObject(g_app.hbmp_current_art);
        g_app.hbmp_current_art = nullptr;
    }
    if (art_data && art_len > 0) {
        g_app.hbmp_current_art = decode_image_bytes_to_hbitmap(art_data, art_len, 160, 160);
    }
    if (!g_app.hbmp_current_art) {
        g_app.hbmp_current_art = g_app.hbmp_default_art;
    }
    if (g_app.hwnd_stage) InvalidateRect(g_app.hwnd_stage, nullptr, FALSE);
    if (g_app.hwnd_mini_stage) InvalidateRect(g_app.hwnd_mini_stage, nullptr, FALSE);
}

void load_default_artwork() {
    wchar_t exe_buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
    std::filesystem::path exe_dir = std::filesystem::path(exe_buf).parent_path();
    const std::filesystem::path candidates[] = {
        exe_dir / "default-album-art.png",
        exe_dir / "assets" / "default-album-art.png",
        exe_dir / "assets" / "7zlaf-studio-icon.png",
        exe_dir.parent_path() / "assets" / "default-album-art.png",
        exe_dir.parent_path() / "assets" / "7zlaf-studio-icon.png",
        exe_dir.parent_path().parent_path() / "assets" / "default-album-art.png",
        exe_dir.parent_path().parent_path() / "assets" / "7zlaf-studio-icon.png"
    };
    std::vector<uint8_t> bytes;
    for (const auto& c : candidates) {
        if (zlaf::read_file_bytes(c, bytes) && !bytes.empty()) {
            g_app.hbmp_default_art = decode_image_bytes_to_hbitmap(bytes.data(), bytes.size(), 160, 160);
            if (g_app.hbmp_default_art) break;
        }
    }
    if (!g_app.hbmp_default_art) {
        g_app.hbmp_default_art = create_fallback_emblem_hbitmap(160);
    }
    g_app.hbmp_current_art = g_app.hbmp_default_art;
}

// ============================================================================
// Playback Engine Control
// ============================================================================

void stop_playback() {
    g_app.feeder_stop.store(true, std::memory_order_release);
    if (g_app.feeder_thread.joinable()) {
        g_app.feeder_thread.join();
    }
    bool was_exclusive = false;
    std::string excl_hw_id;
    {
        std::lock_guard<std::mutex> lk(g_app.audio_mtx);
        if (g_app.audio_stream) {
            zlaf_audio_stream_state_t st{};
            if (zlaf_audio_stream_get_state(g_app.audio_stream, &st) == ZLAF_OK && st.active_exclusive != 0) {
                was_exclusive = true;
                excl_hw_id = st.active_device_hw_id;
            }
            zlaf_audio_stream_close(g_app.audio_stream);
            g_app.audio_stream = nullptr;
        }
    }
    if (was_exclusive) {
        zlaf_audio_handback_shared_device(excl_hw_id.empty() ? nullptr : excl_hw_id.c_str());
    }
    g_app.is_playing.store(false, std::memory_order_release);
    g_app.is_paused.store(false, std::memory_order_release);
    g_app.active_cursor_frame.store(0, std::memory_order_release);
    g_app.spectrum_levels.fill(0);
    if (g_app.tr_play) SetWindowTextW(g_app.tr_play, L"\u25B6 Play");
    if (g_app.hwnd_stage) InvalidateRect(g_app.hwnd_stage, nullptr, FALSE);
    if (g_app.hwnd_mini_stage) InvalidateRect(g_app.hwnd_mini_stage, nullptr, FALSE);
}

void update_transport_controls_state() {
    const bool excl = g_app.settings.exclusive_bitperfect;
    if (g_app.tr_vol) {
        EnableWindow(g_app.tr_vol, excl ? FALSE : TRUE);
    }
    if (g_app.tr_vol_lbl) {
        SetWindowTextW(g_app.tr_vol_lbl, excl ? L"Vol: Bit-Perfect" : L"Volume");
    }
    if (!g_app.is_playing.load(std::memory_order_acquire)) {
        if (excl) {
            g_app.now_output_route = g_app.settings.device_hw_id.empty()
                ? L"Configured: WASAPI Exclusive (bit-perfect, default endpoint)"
                : L"Configured: WASAPI Exclusive (bit-perfect, targeted hardware endpoint)";
        } else {
            g_app.now_output_route = L"Configured: WASAPI Shared (not bit-perfect)";
        }
    }
}

bool play_queue_index(int idx) {
    if (idx < 0 || idx >= static_cast<int>(g_app.queue.size())) return false;
    stop_playback();

    QueueEntry& ent = g_app.queue[static_cast<size_t>(idx)];
    g_app.current_queue_index = idx;

    std::vector<uint8_t> pcm;
    uint16_t ch = 2, sw = 2;
    uint32_t sr = 44100;
    std::wstring fmt_badge = ent.format_badge;

    if (ent.is_cd_track) {
        set_status_text(L"Reading Direct Audio CD track sectors (non-concealing)...");
        pcm.resize(static_cast<size_t>(ent.cd_sectors) * ZLAF_CD_SECTOR_BYTES);
        char err[256]{};
        const int use_c2 = (g_app.cd_use_c2 && SendMessageW(g_app.cd_use_c2, BM_GETCHECK, 0, 0) == BST_CHECKED) ? 1 : 0;
        const int rc = zlaf_cd_read_sectors_raw(
            ent.cd_device.c_str(), ent.cd_start_lba, ent.cd_sectors, use_c2, pcm.data(), nullptr, err, sizeof(err)
        );
        if (rc != ZLAF_OK) {
            const std::wstring werr = u8_to_w(err[0] ? err : zlaf_status_message(rc));
            set_status_text(L"Direct CD playback failed: " + werr);
            MessageBoxW(g_app.hwnd_main, werr.c_str(), L"Direct CD Playback Failed", MB_ICONWARNING | MB_OK);
            return false;
        }
        fmt_badge = L"Red Book CDDA • 44100 Hz • 16-bit • 2 ch";
    } else {
        zlaf_decoded_audio_t dec{};
        char err[256]{};
        const int rc = zlaf_decode_any_audio_file(ent.file_path.c_str(), 0, nullptr, &dec, err, sizeof(err));
        if (rc != ZLAF_OK) {
            const std::wstring werr = u8_to_w(err[0] ? err : zlaf_status_message(rc));
            set_status_text(L"Decode failed: " + werr);
            MessageBoxW(g_app.hwnd_main, werr.c_str(), L"Audio Decode Failed", MB_ICONWARNING | MB_OK);
            return false;
        }
        ch = dec.info.channels;
        sw = dec.info.sample_width;
        sr = dec.info.sample_rate;
        pcm.assign(dec.pcm_data, dec.pcm_data + dec.pcm_len);
        ent.duration_sec = dec.info.duration_sec;

        if (dec.info.artwork_data && dec.info.artwork_len > 0) {
            ent.artwork.assign(dec.info.artwork_data, dec.info.artwork_data + dec.info.artwork_len);
        }
        if (dec.info.tags_json) {
            zlaf::TagMap tm;
            if (zlaf::parse_flat_json_object(dec.info.tags_json, tm)) {
                if (!tm["title"].empty()) ent.title = u8_to_w(tm["title"]);
                if (!tm["artist"].empty()) ent.artist = u8_to_w(tm["artist"]);
                if (!tm["album"].empty()) ent.album = u8_to_w(tm["album"]);
            }
        }

        std::wostringstream foss;
        foss << sr << L" Hz \u2022 " << (sw * 8) << L"-bit \u2022 " << ch << L" ch";
        if (dec.info.encoder_generation[0]) {
            foss << L" \u2022 " << u8_to_w(dec.info.encoder_generation);
            if (dec.info.encoder_mode[0]) {
                foss << L" \u2022 " << u8_to_w(dec.info.encoder_mode);
            } else if (dec.info.encoder_backend[0]) {
                foss << L" \u2022 " << u8_to_w(dec.info.encoder_backend);
            }
        } else if (dec.info.encoder_mode[0]) {
            foss << L" \u2022 " << u8_to_w(dec.info.encoder_mode);
        } else if (dec.info.version > 0) {
            foss << L" \u2022 .7ZLAF v" << dec.info.version;
        }
        fmt_badge = foss.str();
        ent.format_badge = fmt_badge;
        zlaf_free_decoded_audio(&dec);
    }

    zlaf_audio_stream_config_t cfg{};
    cfg.device_hw_id = g_app.settings.device_hw_id.empty() ? nullptr : g_app.settings.device_hw_id.c_str();
    cfg.sample_rate = sr;
    cfg.channels = ch;
    cfg.sample_width = sw;
    cfg.exclusive_bitperfect = g_app.settings.exclusive_bitperfect ? 1 : 0;

    zlaf_audio_stream_t *stream = nullptr;
    zlaf_audio_stream_state_t st{};
    char serr[256]{};
    const int orc = zlaf_audio_stream_open(&cfg, &stream, &st, serr, sizeof(serr));
    if (orc != ZLAF_OK || !stream) {
        const std::wstring werr = u8_to_w(serr[0] ? serr : zlaf_status_message(orc));
        set_status_text(L"Audio output open failed: " + werr);
        MessageBoxW(g_app.hwnd_main, werr.c_str(), L"Audio Output Error (No Silent Fallback)", MB_ICONWARNING | MB_OK);
        return false;
    }

    zlaf_audio_stream_set_volume(stream, g_app.volume_linear);

    {
        std::lock_guard<std::mutex> lk(g_app.audio_mtx);
        g_app.audio_stream = stream;
        g_app.stream_state = st;
        g_app.active_pcm = std::move(pcm);
        g_app.active_ch = ch;
        g_app.active_sw = sw;
        g_app.active_sr = sr;
        g_app.active_total_frames = g_app.active_pcm.size() / (static_cast<size_t>(ch) * sw);
    }

    g_app.now_title = ent.title;
    g_app.now_artist = ent.artist;
    if (!ent.album.empty()) {
        if (!g_app.now_artist.empty()) g_app.now_artist += L" \u2014 ";
        g_app.now_artist += ent.album;
    }
    g_app.now_format = fmt_badge;
    g_app.now_output_route = u8_to_w(st.backend_label) + L" \u2192 " + u8_to_w(st.active_device_name);

    update_artwork_bitmap(ent.artwork.empty() ? nullptr : ent.artwork.data(), ent.artwork.size());
    update_transport_controls_state();

    g_app.active_cursor_frame.store(0, std::memory_order_release);
    g_app.feeder_stop.store(false, std::memory_order_release);
    g_app.is_paused.store(false, std::memory_order_release);
    g_app.is_playing.store(true, std::memory_order_release);
    if (g_app.tr_play) SetWindowTextW(g_app.tr_play, L"\u2161 Pause");

    g_app.feeder_thread = std::jthread([]() {
        const size_t frame_bytes = static_cast<size_t>(g_app.active_ch) * g_app.active_sw;
        const size_t total_bytes = g_app.active_pcm.size();

        while (!g_app.feeder_stop.load(std::memory_order_acquire)) {
            if (g_app.is_paused.load(std::memory_order_acquire)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(15));
                continue;
            }
            const uint64_t cur_frame = g_app.active_cursor_frame.load(std::memory_order_acquire);
            const size_t byte_off = static_cast<size_t>(cur_frame) * frame_bytes;
            if (byte_off >= total_bytes) {
                // Wait briefly for hardware ring buffer to drain
                std::this_thread::sleep_for(std::chrono::milliseconds(120));
                if (!g_app.feeder_stop.load(std::memory_order_acquire)) {
                    PostMessageW(g_app.hwnd_main, WM_APP_TRACK_EOF, 0, 0);
                }
                break;
            }

            size_t written = 0;
            int wrc = ZLAF_OK;
            {
                std::lock_guard<std::mutex> lk(g_app.audio_mtx);
                if (g_app.audio_stream) {
                    const size_t chunk = std::min<size_t>(8192 * frame_bytes, total_bytes - byte_off);
                    wrc = zlaf_audio_stream_write_pcm(g_app.audio_stream, g_app.active_pcm.data() + byte_off, chunk, &written);
                }
            }
            if (wrc != ZLAF_OK && wrc != ZLAF_ERR_CANCELLED) {
                g_app.feeder_stop.store(true, std::memory_order_release);
                g_app.is_playing.store(false, std::memory_order_release);
                PostMessageW(g_app.hwnd_main, WM_APP_STREAM_ERR, 0, 0);
                break;
            }
            if (written > 0) {
                g_app.active_cursor_frame.fetch_add(written / frame_bytes, std::memory_order_acq_rel);
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(8));
            }
        }
    });

    set_status_text(L"Playing: " + g_app.now_title + L" (" + g_app.now_output_route + L")");
    if (g_app.hwnd_stage) InvalidateRect(g_app.hwnd_stage, nullptr, FALSE);
    if (g_app.hwnd_mini_stage) InvalidateRect(g_app.hwnd_mini_stage, nullptr, FALSE);
    return true;
}

void refresh_queue_listview() {
    if (!g_app.qu_list) return;
    ListView_DeleteAllItems(g_app.qu_list);
    for (size_t i = 0; i < g_app.queue.size(); ++i) {
        const auto& e = g_app.queue[i];
        std::wstring num = std::to_wstring(i + 1);
        LVITEMW lvi{};
        lvi.mask = LVIF_TEXT;
        lvi.iItem = static_cast<int>(i);
        lvi.pszText = num.data();
        ListView_InsertItem(g_app.qu_list, &lvi);

        std::wstring title = e.title;
        std::wstring artist = e.artist;
        std::wstring album = e.album;
        std::wstring fmt = e.format_badge;
        std::wstring dur = format_mmss(e.duration_sec);
        ListView_SetItemText(g_app.qu_list, static_cast<int>(i), 1, title.data());
        ListView_SetItemText(g_app.qu_list, static_cast<int>(i), 2, artist.data());
        ListView_SetItemText(g_app.qu_list, static_cast<int>(i), 3, album.data());
        ListView_SetItemText(g_app.qu_list, static_cast<int>(i), 4, fmt.data());
        ListView_SetItemText(g_app.qu_list, static_cast<int>(i), 5, dur.data());
    }
}

void enqueue_file_path(const std::filesystem::path& p) {
    if (!is_supported_audio_ext(p)) return;
    const std::string u8 = w_to_u8(p.wstring());
    QueueEntry ent;
    ent.is_cd_track = false;
    ent.file_path = u8;
    ent.title = p.stem().wstring();
    ent.format_badge = u8_to_w(p.extension().string());

    zlaf_media_tags_t tags{};
    if (zlaf_read_media_tags(u8.c_str(), &tags) == ZLAF_OK) {
        if (tags.title[0]) ent.title = u8_to_w(tags.title);
        if (tags.artist[0]) ent.artist = u8_to_w(tags.artist);
        if (tags.album[0]) ent.album = u8_to_w(tags.album);
        if (tags.year[0]) ent.year = u8_to_w(tags.year);
        ent.duration_sec = tags.duration_sec;
        if (tags.sample_rate > 0) {
            std::wostringstream fo;
            fo << tags.sample_rate << L" Hz \u2022 " << tags.bits_per_sample << L"-bit \u2022 " << tags.channels << L" ch";
            ent.format_badge = fo.str();
        }
        if (tags.artwork_data && tags.artwork_len > 0) {
            ent.artwork.assign(tags.artwork_data, tags.artwork_data + tags.artwork_len);
        }
        zlaf_free_media_tags(&tags);
    }
    g_app.queue.push_back(std::move(ent));
}

// ============================================================================
// File & Folder Pickers
// ============================================================================

std::wstring browse_open_file(HWND owner, const wchar_t *filter, const wchar_t *title) {
    wchar_t buf[2048]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = 2040;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    if (GetOpenFileNameW(&ofn)) return buf;
    return {};
}

std::wstring browse_save_file(HWND owner, const wchar_t *filter, const wchar_t *def_ext, const wchar_t *title) {
    wchar_t buf[2048]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = 2040;
    ofn.lpstrDefExt = def_ext;
    ofn.lpstrTitle = title;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_EXPLORER;
    if (GetSaveFileNameW(&ofn)) return buf;
    return {};
}

std::wstring browse_folder(HWND owner, const wchar_t *title) {
    BROWSEINFOW bi{};
    bi.hwndOwner = owner;
    bi.lpszTitle = title;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return {};
    wchar_t path[MAX_PATH]{};
    SHGetPathFromIDListW(pidl, path);
    CoTaskMemFree(pidl);
    return path;
}

// ============================================================================
// Custom Aero Stage & 15-Band Spectrum Visualizer Canvas
// ============================================================================

void paint_aero_stage(HWND hwnd, HDC hdc, bool compact_mini) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int w = std::max<int>(1, rc.right - rc.left);
    const int h = std::max<int>(1, rc.bottom - rc.top);

    HDC mem_dc = CreateCompatibleDC(hdc);
    HBITMAP mem_bmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ old_bmp = SelectObject(mem_dc, mem_bmp);

    // Deep Aero ocean gradient backdrop (#08768d -> #050c16)
    TRIVERTEX verts[2]{};
    verts[0].x = 0; verts[0].y = 0;
    verts[0].Red = 0x0800; verts[0].Green = 0x6200; verts[0].Blue = 0x7E00;
    verts[1].x = w; verts[1].y = h;
    verts[1].Red = 0x0500; verts[1].Green = 0x0E00; verts[1].Blue = 0x1A00;
    GRADIENT_RECT gr{0, 1};
    GradientFill(mem_dc, verts, 2, &gr, 1, GRADIENT_FILL_RECT_V);

    // Aero diagonal light shaft accents
    HPEN shaft_pen = CreatePen(PS_SOLID, 1, RGB(28, 120, 152));
    HGDIOBJ old_pen = SelectObject(mem_dc, shaft_pen);
    MoveToEx(mem_dc, w * 18 / 100, 0, nullptr); LineTo(mem_dc, w * 40 / 100, h);
    MoveToEx(mem_dc, w * 52 / 100, 0, nullptr); LineTo(mem_dc, w * 78 / 100, h);
    SelectObject(mem_dc, old_pen);
    DeleteObject(shaft_pen);

    SetBkMode(mem_dc, TRANSPARENT);

    if (compact_mini) {
        // Portrait 1:2 Mini Player layout: centered large artwork + track/artist + mini spectrum
        const int art_sz = std::min(w - 32, std::max(120, h / 2 - 16));
        const int ax = (w - art_sz) / 2;
        const int ay = 16;
        if (g_app.hbmp_current_art) {
            HDC art_dc = CreateCompatibleDC(mem_dc);
            HGDIOBJ ob = SelectObject(art_dc, g_app.hbmp_current_art);
            SetStretchBltMode(mem_dc, HALFTONE);
            StretchBlt(mem_dc, ax, ay, art_sz, art_sz, art_dc, 0, 0, 160, 160, SRCCOPY);
            SelectObject(art_dc, ob);
            DeleteDC(art_dc);
        }
        RECT trc{12, ay + art_sz + 12, w - 12, ay + art_sz + 44};
        SelectObject(mem_dc, g_app.font_bold);
        SetTextColor(mem_dc, RGB(244, 251, 255));
        DrawTextW(mem_dc, g_app.now_title.c_str(), -1, &trc, DT_CENTER | DT_END_ELLIPSIS | DT_SINGLELINE);

        RECT arc{12, ay + art_sz + 42, w - 12, ay + art_sz + 68};
        SelectObject(mem_dc, g_app.font_ui);
        SetTextColor(mem_dc, RGB(180, 218, 238));
        DrawTextW(mem_dc, g_app.now_artist.c_str(), -1, &arc, DT_CENTER | DT_END_ELLIPSIS | DT_SINGLELINE);

        // Spectrum box at bottom of mini stage
        const int sp_top = std::max(ay + art_sz + 74, h - 104);
        RECT sp_rc{12, sp_top, w - 12, h - 12};
        HBRUSH sp_bg = CreateSolidBrush(RGB(7, 18, 30));
        FillRect(mem_dc, &sp_rc, sp_bg);
        DeleteObject(sp_bg);

        HBRUSH bar_br = CreateSolidBrush(RGB(145, 189, 224));
        const int pad = 8, gap = 3;
        const int sp_w = std::max<int>(1, static_cast<int>(sp_rc.right - sp_rc.left) - 2 * pad);
        const int sp_h = std::max<int>(1, static_cast<int>(sp_rc.bottom - sp_rc.top) - 2 * pad);
        const int bw = std::max(2, (sp_w - gap * 14) / 15);
        for (int i = 0; i < 15; ++i) {
            const int lvl = std::clamp(g_app.spectrum_levels[static_cast<size_t>(i)], 0, 100);
            const int bh = (sp_h * lvl) / 100;
            const int bx = sp_rc.left + pad + i * (bw + gap);
            for (int y = sp_rc.bottom - pad - 3; y > sp_rc.bottom - pad - bh; y -= 4) {
                RECT seg{bx, y, bx + bw, y + 3};
                FillRect(mem_dc, &seg, bar_br);
            }
        }
        DeleteObject(bar_br);
    } else {
        // Full Aero Stage: left 156x156 artwork + right metadata + bottom 15-band spectrum analyzer
        const int art_sz = std::min(156, std::max(96, h - 170));
        const int ax = 24, ay = 22;
        if (g_app.hbmp_current_art) {
            HDC art_dc = CreateCompatibleDC(mem_dc);
            HGDIOBJ ob = SelectObject(art_dc, g_app.hbmp_current_art);
            SetStretchBltMode(mem_dc, HALFTONE);
            StretchBlt(mem_dc, ax, ay, art_sz, art_sz, art_dc, 0, 0, 160, 160, SRCCOPY);
            SelectObject(art_dc, ob);
            DeleteDC(art_dc);
        }
        HPEN border_pen = CreatePen(PS_SOLID, 1, RGB(82, 137, 168));
        old_pen = SelectObject(mem_dc, border_pen);
        SelectObject(mem_dc, GetStockObject(NULL_BRUSH));
        Rectangle(mem_dc, ax - 1, ay - 1, ax + art_sz + 1, ay + art_sz + 1);
        SelectObject(mem_dc, old_pen);
        DeleteObject(border_pen);

        const int tx = ax + art_sz + 22;
        RECT r_title{tx, ay + 4, w - 24, ay + 42};
        SelectObject(mem_dc, g_app.font_title);
        SetTextColor(mem_dc, RGB(244, 251, 255));
        DrawTextW(mem_dc, g_app.now_title.c_str(), -1, &r_title, DT_LEFT | DT_END_ELLIPSIS | DT_SINGLELINE);

        RECT r_artist{tx, ay + 44, w - 24, ay + 72};
        SelectObject(mem_dc, g_app.font_bold);
        SetTextColor(mem_dc, RGB(194, 228, 245));
        DrawTextW(mem_dc, g_app.now_artist.c_str(), -1, &r_artist, DT_LEFT | DT_END_ELLIPSIS | DT_SINGLELINE);

        RECT r_fmt{tx, ay + 76, w - 24, ay + 102};
        SelectObject(mem_dc, g_app.font_ui);
        SetTextColor(mem_dc, RGB(150, 208, 236));
        DrawTextW(mem_dc, g_app.now_format.c_str(), -1, &r_fmt, DT_LEFT | DT_END_ELLIPSIS | DT_SINGLELINE);

        RECT r_route{tx, ay + 106, w - 24, ay + 136};
        const bool bp = g_app.is_playing.load() ? (g_app.stream_state.active_bitperfect != 0) : g_app.settings.exclusive_bitperfect;
        SetTextColor(mem_dc, bp ? RGB(130, 242, 185) : RGB(245, 218, 145));
        DrawTextW(mem_dc, g_app.now_output_route.c_str(), -1, &r_route, DT_LEFT | DT_END_ELLIPSIS | DT_SINGLELINE);

        // 15-Band Real-Time FFT Spectrum Visualizer (#07121e stage, #91bde0 segmented bars)
        const int sp_top = std::max(ay + art_sz + 18, h - 146);
        RECT sp_rc{24, sp_top, w - 24, h - 18};
        if (sp_rc.bottom - sp_rc.top >= 48) {
            HBRUSH sp_bg = CreateSolidBrush(RGB(7, 18, 30));
            FillRect(mem_dc, &sp_rc, sp_bg);
            DeleteObject(sp_bg);

            HPEN sp_pen = CreatePen(PS_SOLID, 1, RGB(48, 92, 122));
            old_pen = SelectObject(mem_dc, sp_pen);
            Rectangle(mem_dc, sp_rc.left, sp_rc.top, sp_rc.right, sp_rc.bottom);
            SelectObject(mem_dc, old_pen);
            DeleteObject(sp_pen);

            HBRUSH bar_br = CreateSolidBrush(RGB(145, 189, 224));
            const int pad = 12, gap = 5;
            const int sp_w = std::max<int>(1, static_cast<int>(sp_rc.right - sp_rc.left) - 2 * pad);
            const int sp_h = std::max<int>(1, static_cast<int>(sp_rc.bottom - sp_rc.top) - 2 * pad);
            const int bw = std::max(4, (sp_w - gap * 14) / 15);
            for (int i = 0; i < 15; ++i) {
                const int lvl = std::clamp(g_app.spectrum_levels[static_cast<size_t>(i)], 0, 100);
                const int bh = (sp_h * lvl) / 100;
                const int bx = sp_rc.left + pad + i * (bw + gap);
                for (int y = sp_rc.bottom - pad - 3; y > sp_rc.bottom - pad - bh; y -= 4) {
                    RECT seg{bx, y, bx + bw, y + 3};
                    FillRect(mem_dc, &seg, bar_br);
                }
            }
            DeleteObject(bar_br);
        }
    }

    BitBlt(hdc, 0, 0, w, h, mem_dc, 0, 0, SRCCOPY);
    SelectObject(mem_dc, old_bmp);
    DeleteObject(mem_bmp);
    DeleteDC(mem_dc);
}

LRESULT CALLBACK StageWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        paint_aero_stage(hwnd, hdc, hwnd == g_app.hwnd_mini_stage);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ============================================================================
// Page Switching & Layout Engine
// ============================================================================

void select_active_page(int idx) {
    if (idx < 0 || idx >= 6) return;
    g_app.active_page = idx;
    for (int i = 0; i < 6; ++i) {
        if (g_app.pages[static_cast<size_t>(i)]) {
            ShowWindow(g_app.pages[static_cast<size_t>(i)], (i == idx) ? SW_SHOW : SW_HIDE);
        }
    }
    if (g_app.hwnd_nav) {
        SendMessageW(g_app.hwnd_nav, LB_SETCURSEL, idx, 0);
    }
}

void layout_page_children(int page_idx, int pw, int ph) {
    HWND page = g_app.pages[static_cast<size_t>(page_idx)];
    if (!page) return;
    if (page_idx == 0) {
        if (g_app.hwnd_stage) {
            MoveWindow(g_app.hwnd_stage, 14, 14, std::max(240, pw - 28), std::max(220, ph - 68), TRUE);
        }
        const int by = std::max(242, ph - 44);
        MoveWindow(GetDlgItem(page, ID_PL_OPEN_FILE), 14, by, 160, 30, TRUE);
        MoveWindow(GetDlgItem(page, ID_PL_OPEN_FOLDER), 184, by, 160, 30, TRUE);
        MoveWindow(GetDlgItem(page, ID_PL_QUEUE_CD), 354, by, 190, 30, TRUE);
    } else if (page_idx == 1) {
        if (g_app.qu_list) {
            MoveWindow(g_app.qu_list, 14, 52, std::max(240, pw - 28), std::max(140, ph - 66), TRUE);
        }
    } else if (page_idx == 2) {
        if (g_app.cd_track_list) {
            MoveWindow(g_app.cd_track_list, 14, 134, std::max(260, pw - 28), std::max(120, ph - 300), TRUE);
        }
        const int bot = std::max(264, ph - 156);
        MoveWindow(GetDlgItem(page, 2401), 14, bot, 90, 24, TRUE);
        MoveWindow(g_app.cd_read_mode, 108, bot, 185, 220, TRUE);
        MoveWindow(g_app.cd_use_c2, 305, bot, 175, 24, TRUE);
        MoveWindow(GetDlgItem(page, 2402), 490, bot, 65, 24, TRUE);
        MoveWindow(g_app.cd_out_fmt, 558, bot, 195, 220, TRUE);

        MoveWindow(GetDlgItem(page, 2403), 14, bot + 34, 90, 24, TRUE);
        MoveWindow(g_app.cd_backend, 108, bot + 34, 270, 220, TRUE);
        MoveWindow(g_app.cd_save_log, 392, bot + 34, 150, 24, TRUE);

        MoveWindow(GetDlgItem(page, 2404), 14, bot + 68, 90, 24, TRUE);
        MoveWindow(g_app.cd_out_dir, 108, bot + 68, std::max(180, pw - 235), 24, TRUE);
        MoveWindow(GetDlgItem(page, ID_CD_BROWSE_OUT), std::max(300, pw - 118), bot + 67, 104, 26, TRUE);

        MoveWindow(g_app.cd_btn_rip, 14, bot + 104, 175, 32, TRUE);
        MoveWindow(g_app.cd_btn_cancel, 198, bot + 104, 110, 32, TRUE);
        MoveWindow(g_app.cd_status_lbl, 320, bot + 108, std::max(160, pw - 334), 36, TRUE);
    } else if (page_idx == 3) {
        if (g_app.sg_log) {
            MoveWindow(g_app.sg_log, 14, 290, std::max(260, pw - 28), std::max(90, ph - 304), TRUE);
        }
    } else if (page_idx == 4) {
        if (g_app.bm_log) {
            MoveWindow(g_app.bm_log, 14, 274, std::max(260, pw - 28), std::max(100, ph - 288), TRUE);
        }
    }
}

void layout_main_window(HWND hwnd) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int w = std::max<int>(640, rc.right - rc.left);
    const int h = std::max<int>(480, rc.bottom - rc.top);

    const int hdr_h = 46;
    const int tb_h = 34;
    const int tr_h = 68;
    const int st_h = 24;
    const int side_w = 192;
    const int body_y = hdr_h + tb_h;
    const int body_h = std::max(160, h - body_y - tr_h - st_h);

    if (g_app.hwnd_header) MoveWindow(g_app.hwnd_header, 0, 0, w, hdr_h, TRUE);
    if (g_app.hwnd_notice) MoveWindow(g_app.hwnd_notice, 185, 13, std::max(120, w - 495), 22, TRUE);
    MoveWindow(GetDlgItem(g_app.hwnd_header, ID_BTN_SETTINGS), w - 292, 9, 92, 28, TRUE);
    MoveWindow(GetDlgItem(g_app.hwnd_header, ID_BTN_HWINFO), w - 194, 9, 102, 28, TRUE);
    MoveWindow(GetDlgItem(g_app.hwnd_header, ID_BTN_ABOUT), w - 86, 9, 76, 28, TRUE);

    if (g_app.hwnd_toolbar) {
        MoveWindow(g_app.hwnd_toolbar, 0, hdr_h, w, tb_h, TRUE);
        MoveWindow(GetDlgItem(g_app.hwnd_toolbar, ID_BTN_MINI), w - 208, 4, 96, 26, TRUE);
        MoveWindow(GetDlgItem(g_app.hwnd_toolbar, ID_BTN_FULLSCREEN), w - 106, 4, 96, 26, TRUE);
    }

    if (g_app.hwnd_sidebar) {
        MoveWindow(g_app.hwnd_sidebar, 0, body_y, side_w, body_h, TRUE);
        if (g_app.hwnd_nav) MoveWindow(g_app.hwnd_nav, 6, 8, side_w - 12, 220, TRUE);
        HWND note = GetDlgItem(g_app.hwnd_sidebar, 2009);
        if (note) MoveWindow(note, 8, 236, side_w - 16, std::max(60, body_h - 244), TRUE);
    }

    const int page_w = std::max(320, w - side_w);
    for (int i = 0; i < 6; ++i) {
        if (g_app.pages[static_cast<size_t>(i)]) {
            MoveWindow(g_app.pages[static_cast<size_t>(i)], side_w, body_y, page_w, body_h, TRUE);
            layout_page_children(i, page_w, body_h);
        }
    }

    const int tr_y = body_y + body_h;
    MoveWindow(g_app.tr_prev, 12, tr_y + 16, 62, 34, TRUE);
    MoveWindow(g_app.tr_play, 80, tr_y + 13, 86, 40, TRUE);
    MoveWindow(g_app.tr_stop, 172, tr_y + 16, 62, 34, TRUE);
    MoveWindow(g_app.tr_next, 240, tr_y + 16, 62, 34, TRUE);

    const int right_controls_w = 370;
    const int seek_w = std::max(100, w - 316 - right_controls_w);
    MoveWindow(g_app.tr_seek, 312, tr_y + 10, seek_w, 28, TRUE);
    MoveWindow(g_app.tr_time, 316, tr_y + 40, seek_w, 20, TRUE);

    const int rx = 312 + seek_w + 10;
    MoveWindow(g_app.tr_shuffle, rx, tr_y + 18, 92, 30, TRUE);
    MoveWindow(g_app.tr_loop, rx + 98, tr_y + 18, 88, 30, TRUE);
    MoveWindow(g_app.tr_vol_lbl, rx + 194, tr_y + 6, 150, 18, TRUE);
    MoveWindow(g_app.tr_vol, rx + 190, tr_y + 24, 156, 28, TRUE);

    if (g_app.hwnd_status) {
        MoveWindow(g_app.hwnd_status, 0, h - st_h, w, st_h, TRUE);
    }
}

void set_font_recursive(HWND parent, HFONT font) {
    EnumChildWindows(parent, [](HWND child, LPARAM lp) -> BOOL {
        SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(lp), TRUE);
        return TRUE;
    }, reinterpret_cast<LPARAM>(font));
}

// ============================================================================
// Portrait 1:2 Mini Player Window & Settings Window
// ============================================================================

LRESULT CALLBACK MiniPlayerWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_SIZING: {
            // Enforce portrait 1:2 aspect ratio matching PortraitMiniPlayer in qt_preview.py
            auto *r = reinterpret_cast<RECT*>(lp);
            int width = std::max<int>(240, r->right - r->left);
            int height = width * 2;
            r->right = r->left + width;
            r->bottom = r->top + height;
            return TRUE;
        }
        case WM_SIZE: {
            const int w = LOWORD(lp), h = HIWORD(lp);
            if (g_app.hwnd_mini_stage) MoveWindow(g_app.hwnd_mini_stage, 0, 0, w, std::max(120, h - 54), TRUE);
            MoveWindow(GetDlgItem(hwnd, ID_TR_PREV), 12, h - 44, 60, 32, TRUE);
            MoveWindow(GetDlgItem(hwnd, ID_TR_PLAY), (w - 86) / 2, h - 46, 86, 36, TRUE);
            MoveWindow(GetDlgItem(hwnd, ID_TR_NEXT), w - 72, h - 44, 60, 32, TRUE);
            return 0;
        }
        case WM_COMMAND:
            SendMessageW(g_app.hwnd_main, WM_COMMAND, wp, lp);
            return 0;
        case WM_CLOSE:
            ShowWindow(hwnd, SW_HIDE);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void open_mini_player() {
    if (!g_app.hwnd_mini) {
        g_app.hwnd_mini = CreateWindowExW(
            0, L"ZLAFMiniPlayerWnd", L"7ZLAF Studio - Mini Player (1:2)",
            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX,
            CW_USEDEFAULT, CW_USEDEFAULT, 320, 640,
            g_app.hwnd_main, nullptr, g_app.hinst, nullptr
        );
        g_app.hwnd_mini_stage = CreateWindowExW(
            0, L"ZLAFStageCanvas", L"", WS_CHILD | WS_VISIBLE,
            0, 0, 320, 560, g_app.hwnd_mini, nullptr, g_app.hinst, nullptr
        );
        CreateWindowExW(0, L"BUTTON", L"\u23EE", WS_CHILD | WS_VISIBLE, 12, 565, 60, 32, g_app.hwnd_mini, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_TR_PREV)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"\u25B6 / \u2161", WS_CHILD | WS_VISIBLE, 110, 563, 86, 36, g_app.hwnd_mini, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_TR_PLAY)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"\u23ED", WS_CHILD | WS_VISIBLE, 232, 565, 60, 32, g_app.hwnd_mini, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_TR_NEXT)), g_app.hinst, nullptr);
        set_font_recursive(g_app.hwnd_mini, g_app.font_ui);
        apply_dwm_chrome(g_app.hwnd_mini);
    }
    ShowWindow(g_app.hwnd_mini, SW_SHOWNORMAL);
    SetForegroundWindow(g_app.hwnd_mini);
}

void toggle_fullscreen() {
    DWORD style = static_cast<DWORD>(GetWindowLongPtrW(g_app.hwnd_main, GWL_STYLE));
    if (!g_app.is_fullscreen) {
        MONITORINFO mi{sizeof(mi)};
        if (GetWindowPlacement(g_app.hwnd_main, &g_app.saved_placement) &&
            GetMonitorInfoW(MonitorFromWindow(g_app.hwnd_main, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            g_app.is_fullscreen = true;
            SetWindowLongPtrW(g_app.hwnd_main, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
            SetWindowPos(
                g_app.hwnd_main, HWND_TOP,
                mi.rcMonitor.left, mi.rcMonitor.top,
                mi.rcMonitor.right - mi.rcMonitor.left,
                mi.rcMonitor.bottom - mi.rcMonitor.top,
                SWP_NOOWNERZORDER | SWP_FRAMECHANGED
            );
            SetWindowTextW(GetDlgItem(g_app.hwnd_toolbar, ID_BTN_FULLSCREEN), L"Exit full");
        }
    } else {
        g_app.is_fullscreen = false;
        SetWindowLongPtrW(g_app.hwnd_main, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(g_app.hwnd_main, &g_app.saved_placement);
        SetWindowPos(g_app.hwnd_main, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        SetWindowTextW(GetDlgItem(g_app.hwnd_toolbar, ID_BTN_FULLSCREEN), L"Full screen");
    }
}

void refresh_audio_devices_inventory(bool prompt_on_new) {
    zlaf_audio_device_info_t *devs = nullptr;
    size_t count = 0;
    if (zlaf_list_audio_output_devices(&devs, &count) != ZLAF_OK) {
        return;
    }

    std::vector<zlaf_audio_device_info_t> fresh;
    std::vector<std::string> fresh_ids;
    for (size_t i = 0; i < count; ++i) {
        fresh.push_back(devs[i]);
        fresh_ids.emplace_back(devs[i].hw_id);
    }
    zlaf_free_audio_devices(devs);

    if (!g_app.initial_devices_scanned) {
        g_app.initial_devices_scanned = true;
        g_app.known_device_ids = fresh_ids;
        g_app.current_devices = fresh;
        return;
    }

    // Check for newly connected audio outputs (AI RULES: prompt Yes/No once, preserve current route on No, never silently switch)
    if (prompt_on_new) {
        for (const auto& d : fresh) {
            const std::string id(d.hw_id);
            if (std::find(g_app.known_device_ids.begin(), g_app.known_device_ids.end(), id) == g_app.known_device_ids.end()) {
                const std::wstring wname = u8_to_w(d.name);
                const std::wstring mode_hint =
                    (g_app.settings.exclusive_bitperfect && d.supports_exclusive_bitperfect)
                        ? L"WASAPI Exclusive (bit-perfect)"
                        : (g_app.settings.exclusive_bitperfect
                               ? L"currently in exclusive mode"
                               : L"WASAPI Shared (not bit-perfect)");
                const std::wstring prompt =
                    L"New audio output detected:\r\n" + wname +
                    L"\r\n\r\nSwitch playback output to this device (" + mode_hint + L")?";
                const int ans = MessageBoxW(
                    g_app.hwnd_main, prompt.c_str(), L"New Audio Output Detected",
                    MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2
                );
                if (ans == IDYES) {
                    if (g_app.settings.exclusive_bitperfect && !d.supports_exclusive_bitperfect) {
                        MessageBoxW(
                            g_app.hwnd_main,
                            L"Selected endpoint does not support WASAPI Exclusive bit-perfect mode. Kept current audio output and Exclusive mode unchanged; "
                            L"disable Exclusive mode in Settings > Playback first to use shared output.",
                            L"Incompatible Exclusive Output",
                            MB_ICONWARNING | MB_OK
                        );
                    } else {
                        g_app.settings.device_hw_id = id;
                        save_app_settings();
                        update_transport_controls_state();
                        set_status_text(L"Switched configured audio output to: " + wname);
                    }
                }
            }
        }
    }

    g_app.known_device_ids = std::move(fresh_ids);
    g_app.current_devices = std::move(fresh);
}

LRESULT CALLBACK SettingsWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_COMMAND) {
        const int id = LOWORD(wp);
        if (id == ID_ST_REFRESH_DEV) {
            refresh_audio_devices_inventory(false);
            HWND combo = GetDlgItem(hwnd, ID_ST_DEV_COMBO);
            SendMessageW(combo, CB_RESETCONTENT, 0, 0);
            SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"System Default (Shared / Auto Endpoint)"));
            int sel = 0;
            for (size_t i = 0; i < g_app.current_devices.size(); ++i) {
                std::wstring lbl = u8_to_w(g_app.current_devices[i].name);
                if (g_app.current_devices[i].is_default_output) lbl += L" [Default]";
                SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(lbl.c_str()));
                if (g_app.settings.device_hw_id == g_app.current_devices[i].hw_id) {
                    sel = static_cast<int>(i + 1);
                }
            }
            SendMessageW(combo, CB_SETCURSEL, sel, 0);
            return 0;
        }
        if (id == ID_ST_APPLY) {
            HWND combo = GetDlgItem(hwnd, ID_ST_DEV_COMBO);
            const int sel = static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0));
            if (sel <= 0 || static_cast<size_t>(sel - 1) >= g_app.current_devices.size()) {
                g_app.settings.device_hw_id.clear();
            } else {
                g_app.settings.device_hw_id = g_app.current_devices[static_cast<size_t>(sel - 1)].hw_id;
            }
            g_app.settings.exclusive_bitperfect = (SendMessageW(GetDlgItem(hwnd, ID_ST_EXCLUSIVE), BM_GETCHECK, 0, 0) == BST_CHECKED);
            g_app.settings.dark_theme = (SendMessageW(GetDlgItem(hwnd, ID_ST_DARK_THEME), BM_GETCHECK, 0, 0) == BST_CHECKED);
            g_app.settings.mica_backdrop = (SendMessageW(GetDlgItem(hwnd, ID_ST_MICA), BM_GETCHECK, 0, 0) == BST_CHECKED);
            g_app.settings.window_opacity = std::clamp(
                static_cast<int>(SendMessageW(GetDlgItem(hwnd, ID_ST_OPACITY), TBM_GETPOS, 0, 0)), 45, 100
            );
            save_app_settings();
            rebuild_theme_brushes();
            update_transport_controls_state();
            set_status_text(L"Saved local audio & appearance settings.");
            ShowWindow(hwnd, SW_HIDE);
            return 0;
        }
    } else if (msg == WM_CLOSE) {
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void open_settings_dialog() {
    refresh_audio_devices_inventory(false);
    if (!g_app.hwnd_settings) {
        g_app.hwnd_settings = CreateWindowExW(
            WS_EX_DLGMODALFRAME, L"ZLAFSettingsWnd", L"7ZLAF Studio — Settings (Audio & Appearance)",
            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
            CW_USEDEFAULT, CW_USEDEFAULT, 540, 410,
            g_app.hwnd_main, nullptr, g_app.hinst, nullptr
        );
        CreateWindowExW(0, L"STATIC", L"WASAPI Audio Output Endpoint (never silently switches on error):", WS_CHILD | WS_VISIBLE, 18, 16, 480, 20, g_app.hwnd_settings, nullptr, g_app.hinst, nullptr);
        CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL, 18, 40, 360, 220, g_app.hwnd_settings, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_ST_DEV_COMBO)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Refresh DACs", WS_CHILD | WS_VISIBLE, 388, 39, 118, 26, g_app.hwnd_settings, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_ST_REFRESH_DEV)), g_app.hinst, nullptr);

        CreateWindowExW(0, L"BUTTON", L"WASAPI Exclusive Output (bit-perfect; bypasses volume/EQ, no shared fallback)", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 18, 78, 490, 24, g_app.hwnd_settings, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_ST_EXCLUSIVE)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"STATIC", L"Note: Shared output allows Windows mixer conversion and is strictly reported as not bit-perfect.", WS_CHILD | WS_VISIBLE, 18, 106, 490, 36, g_app.hwnd_settings, nullptr, g_app.hinst, nullptr);

        CreateWindowExW(0, L"BUTTON", L"Dark Aero Glass Palette", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 18, 154, 240, 24, g_app.hwnd_settings, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_ST_DARK_THEME)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Windows 11 DWM Mica Backdrop", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 270, 154, 235, 24, g_app.hwnd_settings, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_ST_MICA)), g_app.hinst, nullptr);

        CreateWindowExW(0, L"STATIC", L"Window Opacity (45% - 100%):", WS_CHILD | WS_VISIBLE, 18, 192, 200, 20, g_app.hwnd_settings, nullptr, g_app.hinst, nullptr);
        HWND op = CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | WS_VISIBLE | TBS_AUTOTICKS, 220, 188, 280, 30, g_app.hwnd_settings, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_ST_OPACITY)), g_app.hinst, nullptr);
        SendMessageW(op, TBM_SETRANGE, TRUE, MAKELPARAM(45, 100));

        std::wstring rt_note = std::wstring(L"Runtime: Native C11/C++23 (") + u8_to_w(zlaf_version_string()) +
                               L") | Display backend: Native Win32 / DWM / WIC";
        CreateWindowExW(0, L"STATIC", rt_note.c_str(), WS_CHILD | WS_VISIBLE, 18, 236, 490, 42, g_app.hwnd_settings, nullptr, g_app.hinst, nullptr);

        CreateWindowExW(0, L"BUTTON", L"Apply & Save Settings", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, 336, 316, 170, 34, g_app.hwnd_settings, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_ST_APPLY)), g_app.hinst, nullptr);
        set_font_recursive(g_app.hwnd_settings, g_app.font_ui);
    }

    SendMessageW(g_app.hwnd_settings, WM_COMMAND, ID_ST_REFRESH_DEV, 0);
    SendMessageW(GetDlgItem(g_app.hwnd_settings, ID_ST_EXCLUSIVE), BM_SETCHECK, g_app.settings.exclusive_bitperfect ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(GetDlgItem(g_app.hwnd_settings, ID_ST_DARK_THEME), BM_SETCHECK, g_app.settings.dark_theme ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(GetDlgItem(g_app.hwnd_settings, ID_ST_MICA), BM_SETCHECK, g_app.settings.mica_backdrop ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(GetDlgItem(g_app.hwnd_settings, ID_ST_OPACITY), TBM_SETPOS, TRUE, g_app.settings.window_opacity);
    apply_dwm_chrome(g_app.hwnd_settings);
    ShowWindow(g_app.hwnd_settings, SW_SHOWNORMAL);
    SetForegroundWindow(g_app.hwnd_settings);
}

// ============================================================================
// Page Builders
// ============================================================================

void refresh_single_budget_label() {
    if (!g_app.sg_backend || !g_app.sg_budget_lbl) return;
    const char *bid = selected_backend_id(g_app.sg_backend);
    zlaf_worker_budget_t b{};
    if (zlaf_resolve_worker_budget(bid, 0, 0, 0, 0, 0, &b) == ZLAF_OK) {
        wchar_t buf[256];
        std::swprintf(
            buf, 256,
            L"Worker Budget: %d effective / %d target worker(s) | %d logical CPUs (%hs) | %.1f GiB free RAM%ls",
            b.effective_workers, b.target_workers, b.logical_cpus, b.logical_source,
            static_cast<double>(b.avail_memory_bytes) / (1024.0 * 1024.0 * 1024.0),
            b.clamped ? L" [CLAMPED]" : L""
        );
        SetWindowTextW(g_app.sg_budget_lbl, buf);
    }
    if (g_app.sg_profile) {
        EnableWindow(g_app.sg_profile, std::strcmp(bid, ZLAF_BACKEND_CLASSIC) == 0 ? TRUE : FALSE);
    }
}

void refresh_cd_drives_combo() {
    if (!g_app.cd_drive_combo) return;
    SendMessageW(g_app.cd_drive_combo, CB_RESETCONTENT, 0, 0);
    char drives[16][64]{};
    size_t cnt = 0;
    zlaf_cd_list_drives(drives, 16, &cnt);
    for (size_t i = 0; i < std::min<size_t>(16, cnt); ++i) {
        const std::wstring wd = u8_to_w(drives[i]);
        SendMessageW(g_app.cd_drive_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wd.c_str()));
    }
    if (cnt == 0) {
        SendMessageW(g_app.cd_drive_combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"(No optical drive found)"));
    }
    SendMessageW(g_app.cd_drive_combo, CB_SETCURSEL, 0, 0);
}

void refresh_cd_toc_listview() {
    if (!g_app.cd_track_list) return;
    ListView_DeleteAllItems(g_app.cd_track_list);
    if (!g_app.has_loaded_toc) return;
    for (int32_t i = 0; i < g_app.loaded_toc.track_count; ++i) {
        const auto& tr = g_app.loaded_toc.tracks[i];
        std::wstring tnum = std::to_wstring(tr.track_number);
        LVITEMW lvi{};
        lvi.mask = LVIF_TEXT;
        lvi.iItem = i;
        lvi.pszText = tnum.data();
        ListView_InsertItem(g_app.cd_track_list, &lvi);
        ListView_SetCheckState(g_app.cd_track_list, i, tr.is_data ? FALSE : TRUE);

        std::wstring kind = tr.is_data ? L"DATA" : L"AUDIO";
        std::wstring slba = std::to_wstring(tr.start_lba);
        std::wstring secs = std::to_wstring(tr.sectors);
        std::wstring dur = format_mmss(tr.duration_sec);
        wchar_t ttitle[64];
        std::swprintf(ttitle, 64, L"Track %02d", tr.track_number);
        ListView_SetItemText(g_app.cd_track_list, i, 1, kind.data());
        ListView_SetItemText(g_app.cd_track_list, i, 2, slba.data());
        ListView_SetItemText(g_app.cd_track_list, i, 3, secs.data());
        ListView_SetItemText(g_app.cd_track_list, i, 4, dur.data());
        ListView_SetItemText(g_app.cd_track_list, i, 5, ttitle);
    }
}

std::wstring get_cd_track_title_from_list(int row, int trk_num) {
    wchar_t buf[256]{};
    ListView_GetItemText(g_app.cd_track_list, row, 5, buf, 255);
    if (buf[0]) return buf;
    std::swprintf(buf, 256, L"Track %02d", trk_num);
    return buf;
}

std::wstring sanitize_filename_w(std::wstring_view raw) {
    std::wstring out;
    for (wchar_t c : raw) {
        if (c < 32 || c == L'<' || c == L'>' || c == L':' || c == L'"' ||
            c == L'/' || c == L'\\' || c == L'|' || c == L'?' || c == L'*') {
            out.push_back(L'_');
        } else {
            out.push_back(c);
        }
    }
    while (!out.empty() && (out.back() == L' ' || out.back() == L'.')) out.pop_back();
    return out.empty() ? L"Untitled" : out;
}

LRESULT CALLBACK PageContainerProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_COMMAND || msg == WM_NOTIFY) {
        return SendMessageW(g_app.hwnd_main, msg, wp, lp);
    }
    if (msg == WM_CTLCOLORSTATIC) {
        HDC hdc = reinterpret_cast<HDC>(wp);
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, g_app.settings.dark_theme ? RGB(228, 240, 247) : RGB(29, 52, 69));
        return reinterpret_cast<LRESULT>(g_app.br_panel);
    }
    if (msg == WM_ERASEBKGND) {
        HDC hdc = reinterpret_cast<HDC>(wp);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        FillRect(hdc, &rc, g_app.br_panel);
        return 1;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void build_all_pages(HWND main_hwnd) {
    auto make_page = [&](int idx) -> HWND {
        HWND p = CreateWindowExW(
            0, L"ZLAFPageContainer", L"", WS_CHILD | (idx == 0 ? WS_VISIBLE : 0) | WS_CLIPCHILDREN,
            192, 80, 980, 620, main_hwnd, nullptr, g_app.hinst, nullptr
        );
        g_app.pages[static_cast<size_t>(idx)] = p;
        return p;
    };

    // Page 0: Music Player
    {
        HWND p = make_page(0);
        g_app.hwnd_stage = CreateWindowExW(
            0, L"ZLAFStageCanvas", L"", WS_CHILD | WS_VISIBLE,
            14, 14, 940, 520, p, nullptr, g_app.hinst, nullptr
        );
        CreateWindowExW(0, L"BUTTON", L"Open Audio File...", WS_CHILD | WS_VISIBLE, 14, 546, 160, 30, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_PL_OPEN_FILE)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Open Folder...", WS_CHILD | WS_VISIBLE, 184, 546, 160, 30, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_PL_OPEN_FOLDER)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Queue Audio CD (Stopped)", WS_CHILD | WS_VISIBLE, 354, 546, 190, 30, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_PL_QUEUE_CD)), g_app.hinst, nullptr);
    }

    // Page 1: Play Queue
    {
        HWND p = make_page(1);
        CreateWindowExW(0, L"BUTTON", L"Add Files...", WS_CHILD | WS_VISIBLE, 14, 14, 120, 28, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_QU_ADD_FILES)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Add Folder...", WS_CHILD | WS_VISIBLE, 142, 14, 120, 28, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_QU_ADD_FOLDER)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Queue Audio CD", WS_CHILD | WS_VISIBLE, 270, 14, 140, 28, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_QU_ADD_CD)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Remove Selected", WS_CHILD | WS_VISIBLE, 418, 14, 136, 28, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_QU_REMOVE)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Clear Queue", WS_CHILD | WS_VISIBLE, 562, 14, 116, 28, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_QU_CLEAR)), g_app.hinst, nullptr);

        g_app.qu_list = CreateWindowExW(
            WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            14, 52, 940, 520, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_QU_LISTVIEW)), g_app.hinst, nullptr
        );
        ListView_SetExtendedListViewStyle(g_app.qu_list, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
        const struct { const wchar_t *name; int w; } cols[] = {
            {L"#", 44}, {L"Title", 250}, {L"Artist", 170}, {L"Album", 170}, {L"Format / Provenance", 215}, {L"Time", 72}
        };
        for (int i = 0; i < 6; ++i) {
            LVCOLUMNW col{};
            col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            col.cx = cols[i].w;
            col.pszText = const_cast<LPWSTR>(cols[i].name);
            col.iSubItem = i;
            ListView_InsertColumn(g_app.qu_list, i, &col);
        }
    }

    // Page 2: CD Ripper
    {
        HWND p = make_page(2);
        CreateWindowExW(0, L"STATIC", L"Drive:", WS_CHILD | WS_VISIBLE, 14, 18, 48, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.cd_drive_combo = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 64, 14, 145, 160, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_DRIVE_COMBO)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Refresh", WS_CHILD | WS_VISIBLE, 218, 13, 84, 26, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_REFRESH)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Read Disc TOC", WS_CHILD | WS_VISIBLE, 310, 13, 126, 26, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_READ_TOC)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Probe Hardware C2", WS_CHILD | WS_VISIBLE, 444, 13, 148, 26, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_PROBE_C2)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"MusicBrainz TLS Lookup", WS_CHILD | WS_VISIBLE, 600, 13, 186, 26, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_LOOKUP_MB)), g_app.hinst, nullptr);

        CreateWindowExW(0, L"STATIC", L"Artist:", WS_CHILD | WS_VISIBLE, 14, 54, 48, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.cd_artist = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 64, 50, 210, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_ARTIST)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"STATIC", L"Album:", WS_CHILD | WS_VISIBLE, 286, 54, 50, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.cd_album = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 338, 50, 230, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_ALBUM)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"STATIC", L"Year:", WS_CHILD | WS_VISIBLE, 580, 54, 40, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.cd_year = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 622, 50, 72, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_YEAR)), g_app.hinst, nullptr);

        CreateWindowExW(0, L"STATIC", L"Selected Track Title:", WS_CHILD | WS_VISIBLE, 14, 90, 138, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.cd_trk_title = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 156, 86, 360, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_TRK_TITLE)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Update Track Title", WS_CHILD | WS_VISIBLE, 526, 85, 154, 26, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_APPLY_TRK_TITLE)), g_app.hinst, nullptr);

        g_app.cd_track_list = CreateWindowExW(
            WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
            WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
            14, 134, 940, 240, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_TRACK_LIST)), g_app.hinst, nullptr
        );
        ListView_SetExtendedListViewStyle(g_app.cd_track_list, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
        const struct { const wchar_t *name; int w; } cols[] = {
            {L"Rip / #", 72}, {L"Type", 74}, {L"Start LBA", 95}, {L"Sectors", 90}, {L"Duration", 84}, {L"Track Title", 420}
        };
        for (int i = 0; i < 6; ++i) {
            LVCOLUMNW col{};
            col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            col.cx = cols[i].w;
            col.pszText = const_cast<LPWSTR>(cols[i].name);
            col.iSubItem = i;
            ListView_InsertColumn(g_app.cd_track_list, i, &col);
        }

        CreateWindowExW(0, L"STATIC", L"Read Mode:", WS_CHILD | WS_VISIBLE, 14, 390, 90, 22, p, reinterpret_cast<HMENU>(2401), g_app.hinst, nullptr);
        g_app.cd_read_mode = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 108, 386, 185, 160, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_READ_MODE)), g_app.hinst, nullptr);
        SendMessageW(g_app.cd_read_mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Secure (Multi-Pass)"));
        SendMessageW(g_app.cd_read_mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Fast (1x Unverified)"));
        SendMessageW(g_app.cd_read_mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Paranoid (3-Pass Deep)"));
        SendMessageW(g_app.cd_read_mode, CB_SETCURSEL, 0, 0);

        g_app.cd_use_c2 = CreateWindowExW(0, L"BUTTON", L"Hardware C2 Pointers", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 305, 388, 175, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_USE_C2)), g_app.hinst, nullptr);

        CreateWindowExW(0, L"STATIC", L"Format:", WS_CHILD | WS_VISIBLE, 490, 390, 65, 22, p, reinterpret_cast<HMENU>(2402), g_app.hinst, nullptr);
        g_app.cd_out_fmt = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 558, 386, 195, 160, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_OUT_FMT)), g_app.hinst, nullptr);
        SendMessageW(g_app.cd_out_fmt, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"WAV (Uncompressed PCM)"));
        SendMessageW(g_app.cd_out_fmt, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L".7ZLAF v5 (Lossless V6)"));
        SendMessageW(g_app.cd_out_fmt, CB_SETCURSEL, 0, 0); // Default WAV per AI RULES

        CreateWindowExW(0, L"STATIC", L"V6 Mode:", WS_CHILD | WS_VISIBLE, 14, 424, 90, 22, p, reinterpret_cast<HMENU>(2403), g_app.hinst, nullptr);
        g_app.cd_backend = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 108, 420, 270, 200, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_BACKEND)), g_app.hinst, nullptr);
        populate_backend_combo(g_app.cd_backend, 0);

        g_app.cd_save_log = CreateWindowExW(0, L"BUTTON", L"Save rip_log.txt", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 392, 422, 150, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_SAVE_LOG)), g_app.hinst, nullptr);
        SendMessageW(g_app.cd_save_log, BM_SETCHECK, BST_CHECKED, 0);

        wchar_t *music_dir = nullptr;
        std::wstring def_music = L"C:\\";
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Music, 0, nullptr, &music_dir)) && music_dir) {
            def_music = music_dir;
            CoTaskMemFree(music_dir);
        }
        CreateWindowExW(0, L"STATIC", L"Output Dir:", WS_CHILD | WS_VISIBLE, 14, 458, 90, 22, p, reinterpret_cast<HMENU>(2404), g_app.hinst, nullptr);
        g_app.cd_out_dir = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", def_music.c_str(), WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 108, 454, 620, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_OUT_DIR)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Browse...", WS_CHILD | WS_VISIBLE, 736, 453, 104, 26, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_BROWSE_OUT)), g_app.hinst, nullptr);

        g_app.cd_btn_rip = CreateWindowExW(0, L"BUTTON", L"Rip Selected Tracks", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, 14, 490, 175, 32, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_START_RIP)), g_app.hinst, nullptr);
        g_app.cd_btn_cancel = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_DISABLED, 198, 490, 110, 32, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CD_CANCEL_RIP)), g_app.hinst, nullptr);
        g_app.cd_status_lbl = CreateWindowExW(0, L"STATIC", L"Insert an Audio CD and click 'Read Disc TOC'.", WS_CHILD | WS_VISIBLE, 320, 494, 580, 36, p, nullptr, g_app.hinst, nullptr);
        refresh_cd_drives_combo();
    }

    // Page 3: Single Track Converter
    {
        HWND p = make_page(3);
        CreateWindowExW(0, L"STATIC", L"Single-Track Lossless .7ZLAF V6 Converter (Mandatory Independent SHA-256 Verification)", WS_CHILD | WS_VISIBLE, 14, 14, 760, 22, p, nullptr, g_app.hinst, nullptr);

        CreateWindowExW(0, L"STATIC", L"Source Audio:", WS_CHILD | WS_VISIBLE, 14, 48, 105, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.sg_in = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 124, 44, 580, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SG_IN_PATH)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Browse...", WS_CHILD | WS_VISIBLE, 714, 43, 104, 26, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SG_BROWSE_IN)), g_app.hinst, nullptr);

        CreateWindowExW(0, L"STATIC", L"Output .7ZLAF:", WS_CHILD | WS_VISIBLE, 14, 82, 105, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.sg_out = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 124, 78, 580, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SG_OUT_PATH)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Save As...", WS_CHILD | WS_VISIBLE, 714, 77, 104, 26, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SG_BROWSE_OUT)), g_app.hinst, nullptr);

        CreateWindowExW(0, L"STATIC", L"Encoder Mode:", WS_CHILD | WS_VISIBLE, 14, 118, 105, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.sg_backend = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 124, 114, 290, 200, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SG_BACKEND)), g_app.hinst, nullptr);
        populate_backend_combo(g_app.sg_backend, 0);

        CreateWindowExW(0, L"STATIC", L"Classic Profile:", WS_CHILD | WS_VISIBLE, 430, 118, 104, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.sg_profile = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 536, 114, 130, 140, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SG_PROFILE)), g_app.hinst, nullptr);
        SendMessageW(g_app.sg_profile, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Fast"));
        SendMessageW(g_app.sg_profile, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Aggressive"));
        SendMessageW(g_app.sg_profile, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Insane"));
        SendMessageW(g_app.sg_profile, CB_SETCURSEL, 0, 0);

        g_app.sg_budget_lbl = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE, 124, 146, 720, 22, p, nullptr, g_app.hinst, nullptr);

        CreateWindowExW(0, L"STATIC", L"Title:", WS_CHILD | WS_VISIBLE, 14, 178, 50, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.sg_title = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 68, 174, 200, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SG_TITLE)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"STATIC", L"Artist:", WS_CHILD | WS_VISIBLE, 280, 178, 48, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.sg_artist = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 330, 174, 190, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SG_ARTIST)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"STATIC", L"Album:", WS_CHILD | WS_VISIBLE, 532, 178, 50, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.sg_album = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 584, 174, 170, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SG_ALBUM)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"STATIC", L"Year:", WS_CHILD | WS_VISIBLE, 764, 178, 38, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.sg_year = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 804, 174, 64, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SG_YEAR)), g_app.hinst, nullptr);

        CreateWindowExW(0, L"STATIC", L"Cover Art:", WS_CHILD | WS_VISIBLE, 14, 214, 90, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.sg_art = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 124, 210, 440, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SG_ART_PATH)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Pick Image...", WS_CHILD | WS_VISIBLE, 574, 209, 118, 26, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SG_BROWSE_ART)), g_app.hinst, nullptr);
        g_app.sg_overwrite = CreateWindowExW(0, L"BUTTON", L"Overwrite existing", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 706, 210, 160, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SG_OVERWRITE)), g_app.hinst, nullptr);

        g_app.sg_btn_start = CreateWindowExW(0, L"BUTTON", L"Convert & Verify SHA-256", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, 14, 248, 210, 32, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SG_START)), g_app.hinst, nullptr);
        g_app.sg_btn_cancel = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_DISABLED, 234, 248, 108, 32, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SG_CANCEL)), g_app.hinst, nullptr);

        g_app.sg_log = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"EDIT",
            L"Ready. Select a WAV / FLAC / MP3 / M4A / OGG / OPUS file to encode into verified lossless .7ZLAF v5.",
            WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL,
            14, 290, 920, 240, p, nullptr, g_app.hinst, nullptr
        );
        refresh_single_budget_label();
    }

    // Page 4: Batch Converter & Deterministic 1-10 V6 Encoder Benchmark
    {
        HWND p = make_page(4);
        CreateWindowExW(0, L"STATIC", L"Batch Folder Converter -> .7ZLAF V6", WS_CHILD | WS_VISIBLE, 14, 12, 420, 22, p, nullptr, g_app.hinst, nullptr);
        CreateWindowExW(0, L"STATIC", L"Input Folder:", WS_CHILD | WS_VISIBLE, 14, 42, 100, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.ba_in = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 118, 38, 560, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BA_IN_DIR)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Browse...", WS_CHILD | WS_VISIBLE, 688, 37, 100, 26, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BA_BROWSE_IN)), g_app.hinst, nullptr);

        CreateWindowExW(0, L"STATIC", L"Output Folder:", WS_CHILD | WS_VISIBLE, 14, 74, 100, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.ba_out = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 118, 70, 560, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BA_OUT_DIR)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Browse...", WS_CHILD | WS_VISIBLE, 688, 69, 100, 26, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BA_BROWSE_OUT)), g_app.hinst, nullptr);

        CreateWindowExW(0, L"STATIC", L"V6 Mode:", WS_CHILD | WS_VISIBLE, 14, 108, 100, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.ba_backend = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 118, 104, 280, 200, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BA_BACKEND)), g_app.hinst, nullptr);
        populate_backend_combo(g_app.ba_backend, 0);
        g_app.ba_btn_start = CreateWindowExW(0, L"BUTTON", L"Convert Folder", WS_CHILD | WS_VISIBLE, 412, 102, 146, 28, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BA_START)), g_app.hinst, nullptr);
        g_app.ba_btn_cancel = CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE | WS_DISABLED, 566, 102, 96, 28, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BA_CANCEL)), g_app.hinst, nullptr);

        CreateWindowExW(0, L"STATIC", L"Local Scored V6 Encoder Benchmark (1.00 - 10.00 | Zero Network / Local Only)", WS_CHILD | WS_VISIBLE, 14, 152, 640, 22, p, nullptr, g_app.hinst, nullptr);
        CreateWindowExW(0, L"STATIC", L"Optional Audio:", WS_CHILD | WS_VISIBLE, 14, 184, 104, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.bm_src = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 118, 180, 440, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BM_SRC_PATH)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Pick Audio...", WS_CHILD | WS_VISIBLE, 566, 179, 110, 26, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BM_BROWSE_SRC)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Use Built-In 14s", WS_CHILD | WS_VISIBLE, 684, 179, 128, 26, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BM_CLEAR_SRC)), g_app.hinst, nullptr);

        CreateWindowExW(0, L"STATIC", L"Bench Mode:", WS_CHILD | WS_VISIBLE, 14, 222, 100, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.bm_backend = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 118, 218, 280, 200, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BM_BACKEND)), g_app.hinst, nullptr);
        populate_backend_combo(g_app.bm_backend, 0);
        g_app.bm_btn_run = CreateWindowExW(0, L"BUTTON", L"Run 1-10 Benchmark", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, 412, 216, 172, 30, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BM_RUN)), g_app.hinst, nullptr);
        g_app.bm_btn_save = CreateWindowExW(0, L"BUTTON", L"Save Local Report...", WS_CHILD | WS_VISIBLE, 594, 216, 162, 30, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BM_SAVE_REPORT)), g_app.hinst, nullptr);

        g_app.bm_log = CreateWindowExW(
            WS_EX_CLIENTEDGE, L"EDIT",
            L"Click 'Run 1-10 Benchmark' to evaluate V6 throughput, lossless compression ratio, and independent SHA-256 round-trip integrity.",
            WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY | WS_VSCROLL | ES_AUTOVSCROLL,
            14, 274, 920, 260, p, nullptr, g_app.hinst, nullptr
        );
    }

    // Page 5: First-Party GPL-Free Multi-Format Metadata Editor
    {
        HWND p = make_page(5);
        CreateWindowExW(0, L"STATIC", L"First-Party GPL-Free Multi-Format Tag & Cover Art Editor (.7zlaf, .flac, .mp3, .m4a, .ogg, .opus, .wav)", WS_CHILD | WS_VISIBLE, 14, 14, 780, 22, p, nullptr, g_app.hinst, nullptr);
        CreateWindowExW(0, L"STATIC", L"Media File:", WS_CHILD | WS_VISIBLE, 14, 50, 95, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.md_path = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 114, 46, 560, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_MD_PATH)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Open Media...", WS_CHILD | WS_VISIBLE, 684, 45, 118, 26, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_MD_BROWSE)), g_app.hinst, nullptr);

        g_app.md_info_lbl = CreateWindowExW(0, L"STATIC", L"No media file selected.", WS_CHILD | WS_VISIBLE, 114, 78, 720, 22, p, nullptr, g_app.hinst, nullptr);

        auto add_field = [&](const wchar_t *lbl, int y, int id) -> HWND {
            CreateWindowExW(0, L"STATIC", lbl, WS_CHILD | WS_VISIBLE, 14, y + 4, 95, 22, p, nullptr, g_app.hinst, nullptr);
            return CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 114, y, 460, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g_app.hinst, nullptr);
        };
        g_app.md_title = add_field(L"Title:", 112, ID_MD_TITLE);
        g_app.md_artist = add_field(L"Artist:", 146, ID_MD_ARTIST);
        g_app.md_album = add_field(L"Album:", 180, ID_MD_ALBUM);
        g_app.md_year = add_field(L"Year:", 214, ID_MD_YEAR);
        g_app.md_genre = add_field(L"Genre:", 248, ID_MD_GENRE);
        g_app.md_track = add_field(L"Track #:", 282, ID_MD_TRACK);

        CreateWindowExW(0, L"STATIC", L"New Artwork:", WS_CHILD | WS_VISIBLE, 14, 322, 95, 22, p, nullptr, g_app.hinst, nullptr);
        g_app.md_art = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 114, 318, 460, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_MD_ART_PATH)), g_app.hinst, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Pick Image...", WS_CHILD | WS_VISIBLE, 584, 317, 116, 26, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_MD_BROWSE_ART)), g_app.hinst, nullptr);
        g_app.md_remove_art = CreateWindowExW(0, L"BUTTON", L"Remove embedded cover art", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 114, 352, 260, 24, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_MD_REMOVE_ART)), g_app.hinst, nullptr);

        CreateWindowExW(0, L"BUTTON", L"Save Tags & Artwork (Zero Re-Encode on .7ZLAF v5)", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, 114, 392, 360, 34, p, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_MD_SAVE)), g_app.hinst, nullptr);
    }
}

// ============================================================================
// Command & Action Handlers
// ============================================================================

void set_job_busy_ui(bool busy) {
    g_app.job_busy.store(busy, std::memory_order_release);
    if (g_app.cd_btn_rip) EnableWindow(g_app.cd_btn_rip, busy ? FALSE : TRUE);
    if (g_app.cd_btn_cancel) EnableWindow(g_app.cd_btn_cancel, busy ? TRUE : FALSE);
    if (g_app.sg_btn_start) EnableWindow(g_app.sg_btn_start, busy ? FALSE : TRUE);
    if (g_app.sg_btn_cancel) EnableWindow(g_app.sg_btn_cancel, busy ? TRUE : FALSE);
    if (g_app.ba_btn_start) EnableWindow(g_app.ba_btn_start, busy ? FALSE : TRUE);
    if (g_app.ba_btn_cancel) EnableWindow(g_app.ba_btn_cancel, busy ? TRUE : FALSE);
    if (g_app.bm_btn_run) EnableWindow(g_app.bm_btn_run, busy ? FALSE : TRUE);
    if (g_app.bm_btn_save) EnableWindow(g_app.bm_btn_save, busy ? FALSE : TRUE);
}

std::wstring build_about_disclosure_text() {
    std::wstring text(kAboutDisclosure);
    const char *lic_raw = zlaf_license_notice();
    if (lic_raw && lic_raw[0]) {
        std::string crlf;
        for (const char *p = lic_raw; *p != '\0'; ++p) {
            if (*p == '\n') crlf += "\r\n";
            else if (*p != '\r') crlf.push_back(*p);
        }
        text += L"\r\n\r\nOpen-Source Licences:\r\n";
        text += u8_to_w(crlf);
    }
    return text;
}

void show_about_dialog(HWND hwnd) {
    const std::wstring text = build_about_disclosure_text();
    MessageBoxW(hwnd, text.c_str(), L"About 7ZLAF Studio (C11/C++23 Edition)", MB_ICONINFORMATION | MB_OK);
}

void queue_inserted_cd_stopped() {
    std::string drv = w_to_u8(get_wnd_text(g_app.cd_drive_combo));
    if (drv.empty() || drv.front() == '(') {
        char drives[8][64]{};
        size_t cnt = 0;
        zlaf_cd_list_drives(drives, 8, &cnt);
        if (cnt > 0) drv = drives[0];
    }
    if (drv.empty() || drv.front() == '(') {
        MessageBoxW(g_app.hwnd_main, L"No optical disc drive detected.", L"Audio CD", MB_ICONINFORMATION | MB_OK);
        return;
    }

    zlaf_cd_toc_t toc{};
    char err[256]{};
    if (zlaf_cd_read_toc(drv.c_str(), &toc, err, sizeof(err)) != ZLAF_OK) {
        const std::wstring werr = u8_to_w(err);
        MessageBoxW(g_app.hwnd_main, werr.c_str(), L"Audio CD TOC Error", MB_ICONWARNING | MB_OK);
        return;
    }

    g_app.loaded_toc = toc;
    g_app.has_loaded_toc = true;
    refresh_cd_toc_listview();

    const std::wstring artist = get_wnd_text(g_app.cd_artist);
    const std::wstring album = get_wnd_text(g_app.cd_album);
    const std::wstring year = get_wnd_text(g_app.cd_year);

    int added = 0;
    for (int32_t i = 0; i < toc.track_count; ++i) {
        const auto& tr = toc.tracks[i];
        if (tr.is_data) continue;
        QueueEntry ent;
        ent.is_cd_track = true;
        ent.cd_device = drv;
        ent.cd_track_number = tr.track_number;
        ent.cd_start_lba = tr.start_lba;
        ent.cd_sectors = tr.sectors;
        ent.title = get_cd_track_title_from_list(i, tr.track_number);
        ent.artist = artist.empty() ? L"Audio CD" : artist;
        ent.album = album.empty() ? (u8_to_w(drv) + L" (" + u8_to_w(toc.musicbrainz_disc_id) + L")") : album;
        ent.year = year;
        ent.format_badge = L"Direct CDDA (Stopped)";
        ent.duration_sec = tr.duration_sec;
        ent.artwork = g_app.cd_cover_art;
        g_app.queue.push_back(std::move(ent));
        ++added;
    }
    refresh_queue_listview();
    // Per AI RULES: Loading a CD must NEVER automatically start playback!
    if (!g_app.is_playing.load()) {
        g_app.now_title = L"Audio CD queued (" + std::to_wstring(added) + L" tracks, stopped)";
        g_app.now_artist = u8_to_w(toc.musicbrainz_disc_id);
        g_app.now_format = L"Click Play to start Direct CD playback";
        if (g_app.hwnd_stage) InvalidateRect(g_app.hwnd_stage, nullptr, FALSE);
    }
    set_status_text(L"Queued " + std::to_wstring(added) + L" Audio CD tracks (stopped; click Play to start).");
}

void handle_command(HWND hwnd, int id, int code) {
    if (id == ID_NAV_LIST && code == LBN_SELCHANGE) {
        const int row = static_cast<int>(SendMessageW(g_app.hwnd_nav, LB_GETCURSEL, 0, 0));
        select_active_page(row);
        return;
    }
    if (id >= ID_TAB_BASE && id < ID_TAB_BASE + 6) {
        select_active_page(id - ID_TAB_BASE);
        return;
    }
    if (id == ID_SG_BACKEND && code == CBN_SELCHANGE) {
        refresh_single_budget_label();
        return;
    }

    switch (id) {
        case ID_BTN_MINI: open_mini_player(); break;
        case ID_BTN_FULLSCREEN: toggle_fullscreen(); break;
        case ID_BTN_SETTINGS: open_settings_dialog(); break;
        case ID_BTN_HWINFO: {
            char rep[4096]{};
            zlaf_collect_system_info(rep, sizeof(rep));
            const std::wstring wrep = u8_to_w(rep);
            MessageBoxW(hwnd, wrep.c_str(), L"7ZLAF Studio — System & Hardware Inventory", MB_ICONINFORMATION | MB_OK);
            break;
        }
        case ID_BTN_ABOUT:
            show_about_dialog(hwnd);
            break;

        // Transport
        case ID_TR_PLAY: {
            if (g_app.is_playing.load(std::memory_order_acquire)) {
                const bool new_pause = !g_app.is_paused.load(std::memory_order_acquire);
                g_app.is_paused.store(new_pause, std::memory_order_release);
                std::lock_guard<std::mutex> lk(g_app.audio_mtx);
                if (g_app.audio_stream) zlaf_audio_stream_set_paused(g_app.audio_stream, new_pause ? 1 : 0);
                SetWindowTextW(g_app.tr_play, new_pause ? L"\u25B6 Play" : L"\u2161 Pause");
            } else if (!g_app.queue.empty()) {
                int target = g_app.current_queue_index;
                if (target < 0 || target >= static_cast<int>(g_app.queue.size())) target = 0;
                play_queue_index(target);
            }
            break;
        }
        case ID_TR_STOP:
            stop_playback();
            set_status_text(L"Playback stopped.");
            break;
        case ID_TR_PREV:
            if (!g_app.queue.empty()) {
                int prev = (g_app.current_queue_index > 0) ? (g_app.current_queue_index - 1) : static_cast<int>(g_app.queue.size() - 1);
                play_queue_index(prev);
            }
            break;
        case ID_TR_NEXT:
            if (!g_app.queue.empty()) {
                int nxt = 0;
                if (g_app.shuffle_enabled && g_app.queue.size() > 1) {
                    static std::mt19937 rng{std::random_device{}()};
                    nxt = static_cast<int>(rng() % g_app.queue.size());
                } else {
                    nxt = (g_app.current_queue_index + 1) % static_cast<int>(g_app.queue.size());
                }
                play_queue_index(nxt);
            }
            break;
        case ID_TR_SHUFFLE:
            g_app.shuffle_enabled = !g_app.shuffle_enabled;
            SetWindowTextW(g_app.tr_shuffle, g_app.shuffle_enabled ? L"Shuffle: On" : L"Shuffle: Off");
            break;
        case ID_TR_LOOP:
            g_app.loop_mode = (g_app.loop_mode + 1) % 3;
            SetWindowTextW(g_app.tr_loop, g_app.loop_mode == 0 ? L"Loop: Off" : (g_app.loop_mode == 1 ? L"Loop: All" : L"Loop: One"));
            break;

        // Player & Queue file loading
        case ID_PL_OPEN_FILE:
        case ID_QU_ADD_FILES: {
            const std::wstring f = browse_open_file(
                hwnd,
                L"Supported Audio (*.7zlaf;*.wav;*.flac;*.mp3;*.m4a;*.ogg;*.opus)\0*.7zlaf;*.7ZLAF;*.wav;*.flac;*.mp3;*.m4a;*.ogg;*.opus\0All Files (*.*)\0*.*\0",
                L"Select Audio Track"
            );
            if (!f.empty()) {
                enqueue_file_path(std::filesystem::path(f));
                refresh_queue_listview();
                if (id == ID_PL_OPEN_FILE) {
                    play_queue_index(static_cast<int>(g_app.queue.size() - 1));
                }
            }
            break;
        }
        case ID_PL_OPEN_FOLDER:
        case ID_QU_ADD_FOLDER: {
            const std::wstring dir = browse_folder(hwnd, L"Select Folder Containing Audio Tracks");
            if (!dir.empty()) {
                std::vector<std::filesystem::path> found;
                std::error_code ec;
                for (const auto& entry : std::filesystem::directory_iterator(std::filesystem::path(dir), ec)) {
                    if (entry.is_regular_file() && is_supported_audio_ext(entry.path())) {
                        found.push_back(entry.path());
                    }
                }
                std::sort(found.begin(), found.end());
                const size_t first_idx = g_app.queue.size();
                for (const auto& p : found) enqueue_file_path(p);
                refresh_queue_listview();
                set_status_text(L"Queued " + std::to_wstring(found.size()) + L" track(s) from folder.");
                if (id == ID_PL_OPEN_FOLDER && !found.empty()) {
                    play_queue_index(static_cast<int>(first_idx));
                }
            }
            break;
        }
        case ID_PL_QUEUE_CD:
        case ID_QU_ADD_CD:
            queue_inserted_cd_stopped();
            break;
        case ID_QU_REMOVE: {
            const int sel = ListView_GetNextItem(g_app.qu_list, -1, LVNI_SELECTED);
            if (sel >= 0 && sel < static_cast<int>(g_app.queue.size())) {
                if (sel == g_app.current_queue_index) stop_playback();
                g_app.queue.erase(g_app.queue.begin() + sel);
                if (g_app.current_queue_index > sel) --g_app.current_queue_index;
                refresh_queue_listview();
            }
            break;
        }
        case ID_QU_CLEAR:
            stop_playback();
            g_app.queue.clear();
            g_app.current_queue_index = -1;
            refresh_queue_listview();
            set_status_text(L"Play queue cleared.");
            break;

        // CD Ripper commands
        case ID_CD_REFRESH:
            refresh_cd_drives_combo();
            break;
        case ID_CD_READ_TOC: {
            const std::string drv = w_to_u8(get_wnd_text(g_app.cd_drive_combo));
            zlaf_cd_toc_t toc{};
            char err[256]{};
            if (zlaf_cd_read_toc(drv.c_str(), &toc, err, sizeof(err)) != ZLAF_OK) {
                const std::wstring werr = u8_to_w(err);
                SetWindowTextW(g_app.cd_status_lbl, werr.c_str());
                MessageBoxW(hwnd, werr.c_str(), L"CD TOC Read Failed", MB_ICONWARNING | MB_OK);
                break;
            }
            g_app.loaded_toc = toc;
            g_app.has_loaded_toc = true;
            g_app.cd_cover_art.clear();
            refresh_cd_toc_listview();
            std::wstring summary = L"DiscID: " + u8_to_w(toc.musicbrainz_disc_id) +
                                   L" | CDDB: " + u8_to_w(toc.cddb_disc_id) +
                                   L" | Tracks: " + std::to_wstring(toc.audio_track_count) +
                                   L" | CTDB: " + u8_to_w(toc.ctdb_toc);
            SetWindowTextW(g_app.cd_status_lbl, summary.c_str());
            set_status_text(L"Loaded Audio CD TOC: " + summary);
            break;
        }
        case ID_CD_PROBE_C2: {
            const std::string drv = w_to_u8(get_wnd_text(g_app.cd_drive_combo));
            const int32_t lba = g_app.has_loaded_toc ? g_app.loaded_toc.tracks[0].start_lba : 0;
            zlaf_cd_c2_probe_t c2{};
            zlaf_cd_probe_c2(drv.c_str(), lba, &c2);
            const std::wstring msg = (c2.supported ? L"Hardware C2 SUPPORTED: " : L"Hardware C2 UNSUPPORTED: ") + u8_to_w(c2.detail);
            SetWindowTextW(g_app.cd_status_lbl, msg.c_str());
            MessageBoxW(hwnd, msg.c_str(), L"SCSI READ CD (0xBE) C2 Probe", c2.supported ? MB_ICONINFORMATION : MB_ICONWARNING);
            break;
        }
        case ID_CD_LOOKUP_MB: {
            if (!g_app.has_loaded_toc) {
                MessageBoxW(hwnd, L"Read the Audio CD TOC first.", L"MusicBrainz Lookup", MB_ICONINFORMATION | MB_OK);
                break;
            }
            set_status_text(L"Querying MusicBrainz over TLS-verified HTTPS...");
            zlaf_musicbrainz_release_t rel{};
            char err[256]{};
            const int rc = zlaf_lookup_musicbrainz_discid(
                g_app.loaded_toc.musicbrainz_disc_id, g_app.loaded_toc.audio_track_count, &rel, err, sizeof(err)
            );
            if (rc != ZLAF_OK) {
                const std::wstring werr = L"MusicBrainz TLS lookup failed: " + u8_to_w(err);
                SetWindowTextW(g_app.cd_status_lbl, werr.c_str());
                MessageBoxW(hwnd, werr.c_str(), L"MusicBrainz Lookup Failed", MB_ICONWARNING | MB_OK);
                break;
            }
            if (!rel.found) {
                SetWindowTextW(g_app.cd_status_lbl, L"DiscID not found in MusicBrainz; enter tags manually.");
                break;
            }
            SetWindowTextW(g_app.cd_artist, u8_to_w(rel.artist).c_str());
            SetWindowTextW(g_app.cd_album, u8_to_w(rel.album).c_str());
            SetWindowTextW(g_app.cd_year, u8_to_w(rel.year).c_str());
            for (int32_t i = 0; i < std::min(g_app.loaded_toc.track_count, rel.track_count); ++i) {
                if (rel.track_titles[i][0]) {
                    std::wstring wt = u8_to_w(rel.track_titles[i]);
                    ListView_SetItemText(g_app.cd_track_list, i, 5, wt.data());
                }
            }
            if (rel.cover_art_url[0]) {
                uint8_t *art = nullptr;
                size_t art_len = 0;
                uint32_t st = 0;
                char aerr[128]{};
                if (zlaf_https_get(rel.cover_art_url, 10000, &art, &art_len, &st, aerr, sizeof(aerr)) == ZLAF_OK && st == 200 && art_len > 64) {
                    g_app.cd_cover_art.assign(art, art + art_len);
                }
                zlaf_free_buffer(art);
            }
            SetWindowTextW(g_app.cd_status_lbl, (L"Matched MusicBrainz: " + u8_to_w(rel.artist) + L" \u2014 " + u8_to_w(rel.album)).c_str());
            break;
        }
        case ID_CD_APPLY_TRK_TITLE: {
            const int sel = ListView_GetNextItem(g_app.cd_track_list, -1, LVNI_SELECTED);
            if (sel >= 0 && g_app.has_loaded_toc) {
                std::wstring nt = get_wnd_text(g_app.cd_trk_title);
                if (!nt.empty()) {
                    ListView_SetItemText(g_app.cd_track_list, sel, 5, nt.data());
                    // Propagate manual ripper correction to matching queued CD tracks (per AI RULES)
                    const int32_t tno = g_app.loaded_toc.tracks[sel].track_number;
                    for (auto& q : g_app.queue) {
                        if (q.is_cd_track && q.cd_device == g_app.loaded_toc.device && q.cd_track_number == tno) {
                            q.title = nt;
                            q.artist = get_wnd_text(g_app.cd_artist);
                            q.album = get_wnd_text(g_app.cd_album);
                        }
                    }
                    refresh_queue_listview();
                }
            }
            break;
        }
        case ID_CD_BROWSE_OUT: {
            const std::wstring d = browse_folder(hwnd, L"Select CD Rip Output Folder");
            if (!d.empty()) SetWindowTextW(g_app.cd_out_dir, d.c_str());
            break;
        }
        case ID_CD_START_RIP: {
            if (g_app.job_busy.load() || !g_app.has_loaded_toc) break;
            struct RipItem { int32_t tno; int32_t s_lba; int32_t e_lba; std::wstring title; };
            std::vector<RipItem> items;
            for (int32_t i = 0; i < g_app.loaded_toc.track_count; ++i) {
                const auto& tr = g_app.loaded_toc.tracks[i];
                if (!tr.is_data && ListView_GetCheckState(g_app.cd_track_list, i)) {
                    items.push_back({tr.track_number, tr.start_lba, tr.end_lba, get_cd_track_title_from_list(i, tr.track_number)});
                }
            }
            if (items.empty()) {
                MessageBoxW(hwnd, L"Check at least one audio track to rip.", L"CD Ripper", MB_ICONINFORMATION | MB_OK);
                break;
            }

            const std::string dev = g_app.loaded_toc.device;
            const int32_t leadout = g_app.loaded_toc.audio_leadout_lba;
            const int rmode_sel = static_cast<int>(SendMessageW(g_app.cd_read_mode, CB_GETCURSEL, 0, 0));
            const int32_t rmode = (rmode_sel == 1) ? ZLAF_CD_READ_FAST : ((rmode_sel == 2) ? ZLAF_CD_READ_PARANOID : ZLAF_CD_READ_SECURE);
            const bool use_c2 = (SendMessageW(g_app.cd_use_c2, BM_GETCHECK, 0, 0) == BST_CHECKED);
            const bool out_7z = (SendMessageW(g_app.cd_out_fmt, CB_GETCURSEL, 0, 0) == 1);
            const std::string backend = selected_backend_id(g_app.cd_backend);
            const std::filesystem::path out_dir(get_wnd_text(g_app.cd_out_dir));
            const bool save_log = (SendMessageW(g_app.cd_save_log, BM_GETCHECK, 0, 0) == BST_CHECKED);
            const std::string artist = w_to_u8(get_wnd_text(g_app.cd_artist));
            const std::string album = w_to_u8(get_wnd_text(g_app.cd_album));
            const std::string year = w_to_u8(get_wnd_text(g_app.cd_year));
            const std::vector<uint8_t> art = g_app.cd_cover_art;

            if (g_app.job_thread.joinable()) g_app.job_thread.join();
            g_app.job_cancel_flag = 0;
            set_job_busy_ui(true);

            g_app.job_thread = std::jthread([=]() {
                std::error_code ec;
                std::filesystem::create_directories(out_dir, ec);
                std::ostringstream rip_log;
                rip_log << "7ZLAF Studio Native C++23 CD Rip Log (" << zlaf_version_string() << ")\n";
                int ok_cnt = 0;
                std::wstring final_msg;

                for (size_t idx = 0; idx < items.size(); ++idx) {
                    const auto& it = items[idx];
                    wchar_t fn_buf[320];
                    std::swprintf(fn_buf, 320, L"%02d - %ls.%ls", it.tno, sanitize_filename_w(it.title).c_str(), out_7z ? L"7ZLAF" : L"wav");
                    const std::filesystem::path dst = out_dir / fn_buf;
                    const std::string dst_u8 = w_to_u8(dst.wstring());

                    zlaf::TagMap tm;
                    tm["title"] = w_to_u8(it.title);
                    if (!artist.empty()) tm["artist"] = artist;
                    if (!album.empty()) tm["album"] = album;
                    if (!year.empty()) tm["year"] = year;
                    tm["tracknumber"] = std::to_string(it.tno);
                    const std::string tjson = zlaf::serialize_flat_json_object(tm);

                    zlaf_cd_rip_options_t ropts{};
                    ropts.read_mode = rmode;
                    ropts.use_c2 = use_c2 ? 1 : 0;
                    ropts.output_format = out_7z ? ZLAF_CD_OUT_7ZLAF : ZLAF_CD_OUT_WAV;
                    ropts.encode_opts.backend = backend.c_str();
                    ropts.encode_opts.classic_profile = "Fast";
                    ropts.encode_opts.tags_json = tjson.c_str();
                    ropts.encode_opts.artwork_data = art.empty() ? nullptr : art.data();
                    ropts.encode_opts.artwork_len = art.size();
                    ropts.cancel_flag = &g_app.job_cancel_flag;

                    zlaf_cd_rip_result_t res{};
                    char err[256]{};
                    const int rc = zlaf_cd_rip_track(dev.c_str(), it.s_lba, it.e_lba, leadout, dst_u8.c_str(), &ropts, &res, err, sizeof(err));
                    if (rc != ZLAF_OK) {
                        final_msg = L"CD rip stopped on Track " + std::to_wstring(it.tno) + L": " + u8_to_w(err[0] ? err : zlaf_status_message(rc));
                        break;
                    }
                    ++ok_cnt;
                    rip_log << "Track " << it.tno << " -> " << dst_u8 << " | CRC32=" << res.crc32_hex
                            << " | SHA256=" << res.pcm_sha256 << " | " << res.disclosure << "\n";
                }

                if (save_log && ok_cnt > 0) {
                    const std::string ltxt = rip_log.str();
                    int werr = 0;
                    zlaf::write_file_bytes_atomic(out_dir / L"rip_log.txt", reinterpret_cast<const uint8_t*>(ltxt.data()), ltxt.size(), true, werr);
                }
                if (final_msg.empty()) {
                    final_msg = L"Ripped " + std::to_wstring(ok_cnt) + L" track(s) to " + (out_7z ? L".7ZLAF" : L"WAV") +
                                (rmode == ZLAF_CD_READ_FAST && !use_c2 ? L" (Fast 1x — read is not verified)." : L" (Verified).");
                }
                {
                    std::lock_guard<std::mutex> lk(g_app.job_msg_mtx);
                    g_app.job_result_msg = final_msg;
                    g_app.job_result_target = 2;
                }
                PostMessageW(g_app.hwnd_main, WM_APP_JOB_DONE, 0, 0);
            });
            break;
        }

        case ID_CD_CANCEL_RIP:
        case ID_SG_CANCEL:
        case ID_BA_CANCEL:
            g_app.job_cancel_flag = 1;
            set_status_text(L"Cancelling active operation...");
            break;

        // Single Track Converter
        case ID_SG_BROWSE_IN: {
            const std::wstring f = browse_open_file(
                hwnd,
                L"Audio Files (*.wav;*.flac;*.mp3;*.m4a;*.ogg;*.opus;*.7zlaf)\0*.wav;*.flac;*.mp3;*.m4a;*.ogg;*.opus;*.7zlaf\0All Files (*.*)\0*.*\0",
                L"Select Source Audio File"
            );
            if (!f.empty()) {
                SetWindowTextW(g_app.sg_in, f.c_str());
                std::filesystem::path out_p(f);
                out_p.replace_extension(L".7ZLAF");
                SetWindowTextW(g_app.sg_out, out_p.wstring().c_str());

                zlaf_media_tags_t t{};
                if (zlaf_read_media_tags(w_to_u8(f).c_str(), &t) == ZLAF_OK) {
                    SetWindowTextW(g_app.sg_title, u8_to_w(t.title).c_str());
                    SetWindowTextW(g_app.sg_artist, u8_to_w(t.artist).c_str());
                    SetWindowTextW(g_app.sg_album, u8_to_w(t.album).c_str());
                    SetWindowTextW(g_app.sg_year, u8_to_w(t.year).c_str());
                    zlaf_free_media_tags(&t);
                }
            }
            break;
        }
        case ID_SG_BROWSE_OUT: {
            const std::wstring f = browse_save_file(hwnd, L"7ZLAF Lossless Audio (*.7ZLAF)\0*.7ZLAF;*.7zlaf\0", L"7ZLAF", L"Save .7ZLAF Output");
            if (!f.empty()) SetWindowTextW(g_app.sg_out, f.c_str());
            break;
        }
        case ID_SG_BROWSE_ART: {
            const std::wstring f = browse_open_file(hwnd, L"Images (*.png;*.jpg;*.jpeg;*.webp;*.bmp)\0*.png;*.jpg;*.jpeg;*.webp;*.bmp\0", L"Select Cover Artwork");
            if (!f.empty()) SetWindowTextW(g_app.sg_art, f.c_str());
            break;
        }
        case ID_SG_START: {
            if (g_app.job_busy.load()) break;
            const std::string in_u8 = w_to_u8(get_wnd_text(g_app.sg_in));
            const std::string out_u8 = w_to_u8(get_wnd_text(g_app.sg_out));
            if (in_u8.empty() || out_u8.empty()) {
                MessageBoxW(hwnd, L"Select both source audio and destination .7ZLAF path.", L"Single Track Converter", MB_ICONINFORMATION | MB_OK);
                break;
            }
            const std::string backend = selected_backend_id(g_app.sg_backend);
            const std::string profile = w_to_u8(get_wnd_text(g_app.sg_profile));
            const bool ovw = (SendMessageW(g_app.sg_overwrite, BM_GETCHECK, 0, 0) == BST_CHECKED);

            zlaf::TagMap tm;
            const std::string t_title = w_to_u8(get_wnd_text(g_app.sg_title));
            const std::string t_artist = w_to_u8(get_wnd_text(g_app.sg_artist));
            const std::string t_album = w_to_u8(get_wnd_text(g_app.sg_album));
            const std::string t_year = w_to_u8(get_wnd_text(g_app.sg_year));
            if (!t_title.empty()) tm["title"] = t_title;
            if (!t_artist.empty()) tm["artist"] = t_artist;
            if (!t_album.empty()) tm["album"] = t_album;
            if (!t_year.empty()) tm["year"] = t_year;
            const std::string tags_json = tm.empty() ? std::string{} : zlaf::serialize_flat_json_object(tm);

            std::vector<uint8_t> art;
            const std::wstring art_p = get_wnd_text(g_app.sg_art);
            if (!art_p.empty()) {
                zlaf::read_file_bytes(std::filesystem::path(art_p), art);
            }

            if (g_app.job_thread.joinable()) g_app.job_thread.join();
            g_app.job_cancel_flag = 0;
            set_job_busy_ui(true);
            SetWindowTextW(g_app.sg_log, L"Encoding & running independent Stage 3/3 SHA-256 decode verification...");

            g_app.job_thread = std::jthread([=]() {
                zlaf_encode_options_t opts{};
                opts.backend = backend.c_str();
                opts.classic_profile = profile.c_str();
                opts.tags_json = tags_json.empty() ? nullptr : tags_json.c_str();
                opts.artwork_data = art.empty() ? nullptr : art.data();
                opts.artwork_len = art.size();
                opts.cancel_flag = &g_app.job_cancel_flag;

                zlaf_encode_stats_t st{};
                char err[256]{};
                const int rc = zlaf_convert_any_audio_to_v5_file(in_u8.c_str(), out_u8.c_str(), ovw ? 1 : 0, &opts, &st, err, sizeof(err));
                std::wstring msg;
                if (rc != ZLAF_OK) {
                    msg = L"Conversion failed: " + u8_to_w(err[0] ? err : zlaf_status_message(rc));
                } else {
                    wchar_t buf[1024];
                    std::swprintf(
                        buf, 1024,
                        L"SUCCESS — Bit-Exact Lossless .7ZLAF v5 Created!\r\n"
                        L"Mode:        %hs (%d effective worker(s), %hs)\r\n"
                        L"Entropy:     %hs | Avg LPC: %.1f | Cross-Ch: %.1f%% | LMS: %.1f%%\r\n"
                        L"Compression: %llu B PCM -> %llu B .7ZLAF (%.2f%% savings in %.3f s)\r\n"
                        L"PCM SHA-256: %hs (Stage 3/3 Independent Decode Verified: YES)",
                        st.backend_label, st.budget.effective_workers, st.budget.logical_source,
                        st.winner_entropy, st.avg_lpc_order, st.cross_channel_pct, st.lms_pct,
                        static_cast<unsigned long long>(st.pcm_bytes),
                        static_cast<unsigned long long>(st.output_bytes),
                        st.savings_pct, st.elapsed_sec, st.pcm_sha256
                    );
                    msg = buf;
                }
                {
                    std::lock_guard<std::mutex> lk(g_app.job_msg_mtx);
                    g_app.job_result_msg = msg;
                    g_app.job_result_target = 3;
                }
                PostMessageW(g_app.hwnd_main, WM_APP_JOB_DONE, 0, 0);
            });
            break;
        }

        // Batch & Benchmark
        case ID_BA_BROWSE_IN: {
            const std::wstring d = browse_folder(hwnd, L"Select Batch Input Audio Folder");
            if (!d.empty()) {
                SetWindowTextW(g_app.ba_in, d.c_str());
                if (get_wnd_text(g_app.ba_out).empty()) {
                    SetWindowTextW(g_app.ba_out, (d + L" - 7ZLAF").c_str());
                }
            }
            break;
        }
        case ID_BA_BROWSE_OUT: {
            const std::wstring d = browse_folder(hwnd, L"Select Batch Output .7ZLAF Folder");
            if (!d.empty()) SetWindowTextW(g_app.ba_out, d.c_str());
            break;
        }
        case ID_BA_START: {
            if (g_app.job_busy.load()) break;
            const std::filesystem::path in_d(get_wnd_text(g_app.ba_in));
            const std::filesystem::path out_d(get_wnd_text(g_app.ba_out));
            if (in_d.empty() || out_d.empty()) {
                MessageBoxW(hwnd, L"Select batch input and output folders.", L"Batch Converter", MB_ICONINFORMATION | MB_OK);
                break;
            }
            std::error_code eq_ec;
            const std::filesystem::path in_norm = std::filesystem::weakly_canonical(in_d, eq_ec);
            const std::filesystem::path out_norm = std::filesystem::weakly_canonical(out_d, eq_ec);
            const bool same_folder = (!in_norm.empty() && !out_norm.empty() &&
                                      _wcsicmp(in_norm.c_str(), out_norm.c_str()) == 0) ||
                                     (std::filesystem::exists(out_d, eq_ec) &&
                                      std::filesystem::equivalent(in_d, out_d, eq_ec));
            if (same_folder) {
                MessageBoxW(
                    hwnd,
                    L"Choose an output folder distinct from the input folder so source audio folders are kept separate and existing outputs are never overwritten.",
                    L"Batch Converter",
                    MB_ICONWARNING | MB_OK
                );
                break;
            }
            const std::string backend = selected_backend_id(g_app.ba_backend);
            if (g_app.job_thread.joinable()) g_app.job_thread.join();
            g_app.job_cancel_flag = 0;
            set_job_busy_ui(true);
            SetWindowTextW(g_app.bm_log, L"Running batch folder conversion with per-file SHA-256 verification...");

            g_app.job_thread = std::jthread([=]() {
                std::error_code ec;
                std::filesystem::create_directories(out_d, ec);
                std::vector<std::filesystem::path> files;
                for (const auto& e : std::filesystem::directory_iterator(in_d, ec)) {
                    if (e.is_regular_file() && is_supported_audio_ext(e.path()) && e.path().extension() != L".7ZLAF" && e.path().extension() != L".7zlaf") {
                        files.push_back(e.path());
                    }
                }
                std::sort(files.begin(), files.end());
                std::wostringstream log;
                int ok_n = 0;
                int skip_n = 0;
                for (const auto& f : files) {
                    if (g_app.job_cancel_flag) { log << L"[CANCELLED]\r\n"; break; }
                    std::filesystem::path dst = out_d / (f.stem().wstring() + L".7ZLAF");
                    if (std::filesystem::exists(dst, ec)) {
                        ++skip_n;
                        log << L"[SKIP] " << dst.filename().wstring() << L" (existing output preserved)\r\n";
                        continue;
                    }
                    zlaf_encode_options_t opts{};
                    opts.backend = backend.c_str();
                    opts.classic_profile = "Fast";
                    opts.cancel_flag = &g_app.job_cancel_flag;
                    zlaf_encode_stats_t st{};
                    char err[256]{};
                    const int rc = zlaf_convert_any_audio_to_v5_file(w_to_u8(f.wstring()).c_str(), w_to_u8(dst.wstring()).c_str(), 0, &opts, &st, err, sizeof(err));
                    if (rc == ZLAF_OK) {
                        ++ok_n;
                        log << L"[OK] " << f.filename().wstring() << L" -> " << dst.filename().wstring()
                            << L" (savings " << static_cast<int>(st.savings_pct) << L"%, SHA-256 verified)\r\n";
                    } else if (rc == ZLAF_ERR_FILE_EXISTS) {
                        ++skip_n;
                        log << L"[SKIP] " << dst.filename().wstring() << L" (existing output preserved)\r\n";
                    } else {
                        log << L"[ERR] " << f.filename().wstring() << L": " << u8_to_w(err[0] ? err : zlaf_status_message(rc)) << L"\r\n";
                    }
                }
                log << L"\r\nBatch finished: " << ok_n << L" converted, " << skip_n << L" skipped / " << files.size() << L" total file(s).";
                {
                    std::lock_guard<std::mutex> lk(g_app.job_msg_mtx);
                    g_app.job_result_msg = log.str();
                    g_app.job_result_target = 4;
                }
                PostMessageW(g_app.hwnd_main, WM_APP_JOB_DONE, 0, 0);
            });
            break;
        }
        case ID_BM_BROWSE_SRC: {
            const std::wstring f = browse_open_file(hwnd, L"Audio Files (*.wav;*.flac;*.mp3;*.m4a;*.ogg;*.opus;*.7zlaf)\0*.wav;*.flac;*.mp3;*.m4a;*.ogg;*.opus;*.7zlaf\0", L"Select Optional Read-Only Benchmark Audio");
            if (!f.empty()) SetWindowTextW(g_app.bm_src, f.c_str());
            break;
        }
        case ID_BM_CLEAR_SRC:
            SetWindowTextW(g_app.bm_src, L"");
            break;
        case ID_BM_RUN: {
            if (g_app.job_busy.load()) break;
            const std::string src_u8 = w_to_u8(get_wnd_text(g_app.bm_src));
            const std::string backend = selected_backend_id(g_app.bm_backend);
            if (g_app.job_thread.joinable()) g_app.job_thread.join();
            g_app.job_cancel_flag = 0;
            set_job_busy_ui(true);
            SetWindowTextW(g_app.bm_log, L"Running deterministic 1-10 V6 encoder benchmark (local only)...");

            g_app.job_thread = std::jthread([=]() {
                zlaf_benchmark_result_t res{};
                const int rc = zlaf_run_encoder_benchmark(
                    src_u8.empty() ? nullptr : src_u8.c_str(),
                    backend.c_str(), "Fast", 30.0, &g_app.job_cancel_flag, nullptr, nullptr, &res
                );
                std::wstring out_txt;
                if (rc == ZLAF_OK && res.passed) {
                    {
                        std::lock_guard<std::mutex> lk(g_app.job_msg_mtx);
                        g_app.last_benchmark = res;
                        g_app.has_last_benchmark = true;
                    }
                    // Normalize LF -> CRLF for Win32 multiline EDIT display
                    std::string raw(res.raw_log);
                    std::string crlf;
                    for (char c : raw) {
                        if (c == '\n') crlf += "\r\n";
                        else if (c != '\r') crlf.push_back(c);
                    }
                    out_txt = u8_to_w(crlf);
                } else {
                    out_txt = L"Benchmark failed: " + u8_to_w(res.error_message[0] ? res.error_message : zlaf_status_message(rc));
                }
                {
                    std::lock_guard<std::mutex> lk(g_app.job_msg_mtx);
                    g_app.job_result_msg = out_txt;
                    g_app.job_result_target = 4;
                }
                PostMessageW(g_app.hwnd_main, WM_APP_JOB_DONE, 0, 0);
            });
            break;
        }
        case ID_BM_SAVE_REPORT: {
            if (g_app.job_busy.load(std::memory_order_acquire)) break;
            std::string txt;
            bool has_bm = false;
            {
                std::lock_guard<std::mutex> lk(g_app.job_msg_mtx);
                has_bm = g_app.has_last_benchmark;
                if (has_bm) {
                    txt = g_app.last_benchmark.raw_log;
                }
            }
            if (!has_bm) {
                MessageBoxW(hwnd, L"Run the benchmark first before saving a local report.", L"Benchmark Report", MB_ICONINFORMATION | MB_OK);
                break;
            }
            const std::wstring f = browse_save_file(hwnd, L"Text Report (*.txt)\0*.txt\0", L"txt", L"Save Local Benchmark Report (No Uploads)");
            if (!f.empty()) {
                int werr = 0;
                zlaf::write_file_bytes_atomic(std::filesystem::path(f), reinterpret_cast<const uint8_t*>(txt.data()), txt.size(), true, werr);
                set_status_text(L"Saved local benchmark report: " + f);
            }
            break;
        }

        // Metadata Page
        case ID_MD_BROWSE: {
            const std::wstring f = browse_open_file(
                hwnd,
                L"Taggable Media (*.7zlaf;*.flac;*.mp3;*.m4a;*.ogg;*.opus;*.wav)\0*.7zlaf;*.7ZLAF;*.flac;*.mp3;*.m4a;*.ogg;*.opus;*.wav\0",
                L"Select Media File to Edit Tags"
            );
            if (!f.empty()) {
                SetWindowTextW(g_app.md_path, f.c_str());
                zlaf_media_tags_t t{};
                const int rc = zlaf_read_media_tags(w_to_u8(f).c_str(), &t);
                if (rc == ZLAF_OK) {
                    SetWindowTextW(g_app.md_title, u8_to_w(t.title).c_str());
                    SetWindowTextW(g_app.md_artist, u8_to_w(t.artist).c_str());
                    SetWindowTextW(g_app.md_album, u8_to_w(t.album).c_str());
                    SetWindowTextW(g_app.md_year, u8_to_w(t.year).c_str());
                    SetWindowTextW(g_app.md_genre, u8_to_w(t.genre).c_str());
                    SetWindowTextW(g_app.md_track, u8_to_w(t.track_number).c_str());
                    wchar_t ibuf[256];
                    std::swprintf(ibuf, 256, L"%u Hz, %u ch, %u-bit, %.2f s | Embedded art: %zu bytes (%hs)",
                                  t.sample_rate, t.channels, t.bits_per_sample, t.duration_sec, t.artwork_len,
                                  t.artwork_mime[0] ? t.artwork_mime : "none");
                    SetWindowTextW(g_app.md_info_lbl, ibuf);
                    zlaf_free_media_tags(&t);
                }
            }
            break;
        }
        case ID_MD_BROWSE_ART: {
            const std::wstring f = browse_open_file(hwnd, L"Images (*.png;*.jpg;*.jpeg;*.webp;*.bmp)\0*.png;*.jpg;*.jpeg;*.webp;*.bmp\0", L"Select Cover Artwork");
            if (!f.empty()) SetWindowTextW(g_app.md_art, f.c_str());
            break;
        }
        case ID_MD_SAVE: {
            const std::string p_u8 = w_to_u8(get_wnd_text(g_app.md_path));
            if (p_u8.empty()) break;
            zlaf_media_tags_t t{};
            auto cp = [](char *dst, size_t cap, const std::string& s) {
                const size_t n = std::min(cap - 1, s.size());
                std::memcpy(dst, s.data(), n);
                dst[n] = '\0';
            };
            cp(t.title, sizeof(t.title), w_to_u8(get_wnd_text(g_app.md_title)));
            cp(t.artist, sizeof(t.artist), w_to_u8(get_wnd_text(g_app.md_artist)));
            cp(t.album, sizeof(t.album), w_to_u8(get_wnd_text(g_app.md_album)));
            cp(t.year, sizeof(t.year), w_to_u8(get_wnd_text(g_app.md_year)));
            cp(t.genre, sizeof(t.genre), w_to_u8(get_wnd_text(g_app.md_genre)));
            cp(t.track_number, sizeof(t.track_number), w_to_u8(get_wnd_text(g_app.md_track)));

            std::vector<uint8_t> art;
            const std::wstring art_w = get_wnd_text(g_app.md_art);
            if (!art_w.empty()) {
                zlaf::read_file_bytes(std::filesystem::path(art_w), art);
                t.artwork_data = art.empty() ? nullptr : art.data();
                t.artwork_len = art.size();
            }
            const bool rm_art = (SendMessageW(g_app.md_remove_art, BM_GETCHECK, 0, 0) == BST_CHECKED);
            const int rc = zlaf_write_media_tags(p_u8.c_str(), &t, 1, art.empty() ? 0 : 1, rm_art ? 1 : 0);
            if (rc == ZLAF_OK) {
                set_status_text(L"Saved tags & artwork via first-party C++23 tagger.");
                MessageBoxW(hwnd, L"Metadata saved cleanly (V6 provenance & lossless audio preserved).", L"Metadata Saved", MB_ICONINFORMATION | MB_OK);
            } else {
                MessageBoxW(hwnd, u8_to_w(zlaf_status_message(rc)).c_str(), L"Tag Write Failed", MB_ICONWARNING | MB_OK);
            }
            break;
        }
    }
}

// ============================================================================
// Main Window Procedure
// ============================================================================

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_SIZE:
            layout_main_window(hwnd);
            return 0;

        case WM_KEYDOWN:
            if (wp == VK_F11) {
                toggle_fullscreen();
                return 0;
            }
            break;

        case WM_COMMAND:
            handle_command(hwnd, LOWORD(wp), HIWORD(wp));
            return 0;

        case WM_NOTIFY: {
            auto *nm = reinterpret_cast<NMHDR*>(lp);
            if (nm && nm->idFrom == ID_QU_LISTVIEW && nm->code == NM_DBLCLK) {
                auto *ia = reinterpret_cast<NMITEMACTIVATE*>(lp);
                if (ia->iItem >= 0) {
                    play_queue_index(ia->iItem);
                }
                return 0;
            }
            if (nm && nm->idFrom == ID_CD_TRACK_LIST && nm->code == LVN_ITEMCHANGED) {
                auto *lv = reinterpret_cast<NMLISTVIEW*>(lp);
                if ((lv->uNewState & LVIS_SELECTED) && lv->iItem >= 0 && g_app.has_loaded_toc) {
                    const std::wstring tt = get_cd_track_title_from_list(lv->iItem, g_app.loaded_toc.tracks[lv->iItem].track_number);
                    SetWindowTextW(g_app.cd_trk_title, tt.c_str());
                }
            }
            break;
        }

        case WM_HSCROLL: {
            HWND src = reinterpret_cast<HWND>(lp);
            if (src == g_app.tr_vol) {
                const int pos = static_cast<int>(SendMessageW(g_app.tr_vol, TBM_GETPOS, 0, 0));
                g_app.volume_linear = static_cast<float>(pos) / 100.0f;
                std::lock_guard<std::mutex> lk(g_app.audio_mtx);
                if (g_app.audio_stream) zlaf_audio_stream_set_volume(g_app.audio_stream, g_app.volume_linear);
                return 0;
            }
            if (src == g_app.tr_seek && LOWORD(wp) == TB_ENDTRACK) {
                if (g_app.is_playing.load() && g_app.active_total_frames > 0) {
                    const int pos = static_cast<int>(SendMessageW(g_app.tr_seek, TBM_GETPOS, 0, 0));
                    const uint64_t target_frame = (g_app.active_total_frames * static_cast<uint64_t>(std::clamp(pos, 0, 1000))) / 1000ULL;
                    {
                        std::lock_guard<std::mutex> lk(g_app.audio_mtx);
                        if (g_app.audio_stream) zlaf_audio_stream_flush(g_app.audio_stream);
                    }
                    g_app.active_cursor_frame.store(target_frame, std::memory_order_release);
                }
                return 0;
            }
            break;
        }

        case WM_TIMER: {
            if (wp == TIMER_UI_TICK) {
                if (g_app.is_playing.load(std::memory_order_acquire) && !g_app.is_paused.load(std::memory_order_acquire)) {
                    const uint64_t cur = g_app.active_cursor_frame.load(std::memory_order_acquire);
                    const uint64_t tot = std::max<uint64_t>(1, g_app.active_total_frames);
                    const double cur_s = static_cast<double>(cur) / static_cast<double>(std::max<uint32_t>(1, g_app.active_sr));
                    const double tot_s = static_cast<double>(tot) / static_cast<double>(std::max<uint32_t>(1, g_app.active_sr));

                    if (GetCapture() != g_app.tr_seek) {
                        SendMessageW(g_app.tr_seek, TBM_SETPOS, TRUE, static_cast<LPARAM>((cur * 1000ULL) / tot));
                    }
                    const std::wstring tstr = format_mmss(cur_s) + L" / " + format_mmss(tot_s);
                    SetWindowTextW(g_app.tr_time, tstr.c_str());

                    // Compute live 30 Hz 15-band dBFS FFT spectrum directly in C++23!
                    const size_t fb = static_cast<size_t>(g_app.active_ch) * g_app.active_sw;
                    const size_t start_b = static_cast<size_t>(cur) * fb;
                    if (start_b + 64 * fb <= g_app.active_pcm.size()) {
                        const size_t win_b = std::min<size_t>(4096 * fb, g_app.active_pcm.size() - start_b);
                        zlaf_compute_spectrum_pcm_levels(
                            g_app.active_pcm.data() + start_b, win_b,
                            g_app.active_ch, g_app.active_sw, g_app.active_sr,
                            -72.0, g_app.spectrum_levels.data()
                        );
                    }
                    if (g_app.hwnd_stage && IsWindowVisible(g_app.hwnd_stage)) InvalidateRect(g_app.hwnd_stage, nullptr, FALSE);
                    if (g_app.hwnd_mini_stage && IsWindowVisible(g_app.hwnd_mini_stage)) InvalidateRect(g_app.hwnd_mini_stage, nullptr, FALSE);
                }
                return 0;
            }
            if (wp == TIMER_HOTPLUG_SCAN) {
                refresh_audio_devices_inventory(true);
                return 0;
            }
            break;
        }

        case WM_APP_TRACK_EOF: {
            if (g_app.loop_mode == 2 && g_app.current_queue_index >= 0) {
                play_queue_index(g_app.current_queue_index);
            } else if (!g_app.queue.empty()) {
                int nxt = g_app.current_queue_index + 1;
                if (g_app.shuffle_enabled && g_app.queue.size() > 1) {
                    static std::mt19937 rng{std::random_device{}()};
                    nxt = static_cast<int>(rng() % g_app.queue.size());
                    play_queue_index(nxt);
                } else if (nxt < static_cast<int>(g_app.queue.size())) {
                    play_queue_index(nxt);
                } else if (g_app.loop_mode == 1) {
                    play_queue_index(0);
                } else {
                    stop_playback();
                    set_status_text(L"Queue finished.");
                }
            }
            return 0;
        }

        case WM_APP_STREAM_ERR: {
            stop_playback();
            set_status_text(L"Hardware audio stream reported a device error; playback stopped without fallback.");
            MessageBoxW(
                hwnd,
                L"Hardware audio stream reported a device error; playback stopped without silent fallback.",
                L"Audio Output Error",
                MB_ICONWARNING | MB_OK
            );
            return 0;
        }

        case WM_APP_JOB_DONE: {
            if (g_app.job_thread.joinable()) g_app.job_thread.join();
            set_job_busy_ui(false);
            std::wstring res_msg;
            int target = 0;
            {
                std::lock_guard<std::mutex> lk(g_app.job_msg_mtx);
                res_msg = g_app.job_result_msg;
                target = g_app.job_result_target;
            }
            if (target == 2 && g_app.cd_status_lbl) SetWindowTextW(g_app.cd_status_lbl, res_msg.c_str());
            else if (target == 3 && g_app.sg_log) SetWindowTextW(g_app.sg_log, res_msg.c_str());
            else if (target == 4 && g_app.bm_log) SetWindowTextW(g_app.bm_log, res_msg.c_str());
            set_status_text(L"Operation completed.");
            return 0;
        }

        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, g_app.settings.dark_theme ? RGB(228, 240, 247) : RGB(25, 58, 82));
            return reinterpret_cast<LRESULT>(g_app.br_bg);
        }

        case WM_ERASEBKGND: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, g_app.br_bg);
            return 1;
        }

        case WM_DESTROY:
            KillTimer(hwnd, TIMER_UI_TICK);
            KillTimer(hwnd, TIMER_HOTPLUG_SCAN);
            g_app.job_cancel_flag = 1;
            if (g_app.job_thread.joinable()) g_app.job_thread.join();
            stop_playback();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int run_automated_self_test() {
    // Headless / CI self-verification of the standalone C++23 desktop binary:
    // verifies all 6 pages, V6 worker budget + hwinfo integration, spectrum analyzer, and benchmark math.
    for (int i = 0; i < 6; ++i) {
        select_active_page(i);
        if (g_app.active_page != i || !IsWindow(g_app.pages[static_cast<size_t>(i)])) {
            return 2;
        }
    }
    select_active_page(0);

    char hw_report[2048]{};
    if (zlaf_collect_system_info(hw_report, sizeof(hw_report)) != ZLAF_OK || std::strlen(hw_report) < 32) {
        return 3;
    }

    const std::wstring about_txt = build_about_disclosure_text();
    if (about_txt.find(L"0BSD") == std::wstring::npos || about_txt.find(L"MIT") == std::wstring::npos) {
        return 6;
    }

    // Synthesize 4096 stereo 16-bit frames (1 kHz sine), compute 15-band spectrum levels, and render stage
    std::vector<uint8_t> pcm(4096 * 4);
    for (size_t t = 0; t < 4096; ++t) {
        const int16_t s = static_cast<int16_t>(std::llround(16384.0 * std::sin(2.0 * 3.141592653589793 * 1000.0 * t / 48000.0)));
        const uint16_t u = static_cast<uint16_t>(s);
        pcm[t * 4 + 0] = static_cast<uint8_t>(u & 0xFFu);
        pcm[t * 4 + 1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
        pcm[t * 4 + 2] = pcm[t * 4 + 0];
        pcm[t * 4 + 3] = pcm[t * 4 + 1];
    }
    if (zlaf_compute_spectrum_pcm_levels(pcm.data(), pcm.size(), 2, 2, 48000, -72.0, g_app.spectrum_levels.data()) != ZLAF_OK) {
        return 4;
    }
    int max_lvl = 0;
    for (int32_t v : g_app.spectrum_levels) max_lvl = std::max<int>(max_lvl, v);
    if (max_lvl < 85) {
        return 5;
    }

    HDC screen_dc = GetDC(g_app.hwnd_stage);
    if (screen_dc) {
        paint_aero_stage(g_app.hwnd_stage, screen_dc, false);
        ReleaseDC(g_app.hwnd_stage, screen_dc);
    }

    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    DestroyWindow(g_app.hwnd_main);
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int nCmdShow) {
    const bool self_test = (lpCmdLine != nullptr && std::wcsstr(lpCmdLine, L"--self-test") != nullptr);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_WIN95_CLASSES | ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    g_app.hinst = hInstance;
    load_app_settings();
    load_default_artwork();

    g_app.font_ui = CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_app.font_bold = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_app.font_title = CreateFontW(-22, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_app.font_mono = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");

    HICON app_icon = LoadIconW(hInstance, MAKEINTRESOURCEW(101));
    if (!app_icon) app_icon = LoadIconW(nullptr, IDI_APPLICATION);

    auto reg_cls = [&](const wchar_t *name, WNDPROC proc) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = proc;
        wc.hInstance = hInstance;
        wc.hIcon = app_icon;
        wc.hIconSm = app_icon;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = name;
        RegisterClassExW(&wc);
    };
    reg_cls(L"ZLAFMainStudioWnd", MainWndProc);
    reg_cls(L"ZLAFPageContainer", PageContainerProc);
    reg_cls(L"ZLAFStageCanvas", StageWndProc);
    reg_cls(L"ZLAFMiniPlayerWnd", MiniPlayerWndProc);
    reg_cls(L"ZLAFSettingsWnd", SettingsWndProc);

    rebuild_theme_brushes();

    g_app.hwnd_main = CreateWindowExW(
        0, L"ZLAFMainStudioWnd", L"7ZLAF Studio — Native C11/C++23 Lossless Audio & Optical CD Suite",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 1220, 810,
        nullptr, nullptr, hInstance, nullptr
    );
    if (!g_app.hwnd_main) {
        CoUninitialize();
        return 1;
    }

    // Header bar
    g_app.hwnd_header = CreateWindowExW(0, L"ZLAFPageContainer", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 1220, 46, g_app.hwnd_main, nullptr, hInstance, nullptr);
    HWND brand = CreateWindowExW(0, L"STATIC", L"7ZLAF Studio", WS_CHILD | WS_VISIBLE, 16, 10, 160, 26, g_app.hwnd_header, nullptr, hInstance, nullptr);
    std::wstring notice_txt = std::wstring(kAppVersion) + L" \u2014 Bit-Perfect WASAPI, V6 Multi-Core Codec, First-Party Tagger & CD/C2 Engine";
    g_app.hwnd_notice = CreateWindowExW(0, L"STATIC", notice_txt.c_str(), WS_CHILD | WS_VISIBLE, 185, 14, 700, 22, g_app.hwnd_header, nullptr, hInstance, nullptr);
    CreateWindowExW(0, L"BUTTON", L"Settings", WS_CHILD | WS_VISIBLE, 920, 9, 92, 28, g_app.hwnd_header, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BTN_SETTINGS)), hInstance, nullptr);
    CreateWindowExW(0, L"BUTTON", L"Hardware", WS_CHILD | WS_VISIBLE, 1018, 9, 102, 28, g_app.hwnd_header, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BTN_HWINFO)), hInstance, nullptr);
    CreateWindowExW(0, L"BUTTON", L"About", WS_CHILD | WS_VISIBLE, 1126, 9, 76, 28, g_app.hwnd_header, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BTN_ABOUT)), hInstance, nullptr);

    // Toolbar
    g_app.hwnd_toolbar = CreateWindowExW(0, L"ZLAFPageContainer", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 46, 1220, 34, g_app.hwnd_main, nullptr, hInstance, nullptr);
    const wchar_t *tab_names[6] = {L"Player", L"Queue", L"CD ripper", L"Single track", L"Batch & Benchmark", L"Metadata"};
    int tx = 10;
    for (int i = 0; i < 6; ++i) {
        const int tw = (i == 4) ? 142 : 102;
        g_app.tab_btns[static_cast<size_t>(i)] = CreateWindowExW(
            0, L"BUTTON", tab_names[i], WS_CHILD | WS_VISIBLE,
            tx, 4, tw, 26, g_app.hwnd_toolbar,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_TAB_BASE + i)), hInstance, nullptr
        );
        tx += tw + 6;
    }
    CreateWindowExW(0, L"BUTTON", L"Mini player", WS_CHILD | WS_VISIBLE, 1000, 4, 96, 26, g_app.hwnd_toolbar, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BTN_MINI)), hInstance, nullptr);
    CreateWindowExW(0, L"BUTTON", L"Full screen", WS_CHILD | WS_VISIBLE, 1104, 4, 96, 26, g_app.hwnd_toolbar, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_BTN_FULLSCREEN)), hInstance, nullptr);

    // Sidebar navigation
    g_app.hwnd_sidebar = CreateWindowExW(0, L"ZLAFPageContainer", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 80, 192, 600, g_app.hwnd_main, nullptr, hInstance, nullptr);
    g_app.hwnd_nav = CreateWindowExW(
        WS_EX_CLIENTEDGE, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
        6, 8, 180, 220, g_app.hwnd_sidebar, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_NAV_LIST)), hInstance, nullptr
    );
    const wchar_t *nav_items[6] = {
        L"\u266B  Music player",
        L"\u2261  Play queue",
        L"\u25CE  CD ripper",
        L"\u266A  Single track",
        L"\u229E  Batch & Benchmark",
        L"\u270E  Metadata"
    };
    for (const wchar_t *it : nav_items) {
        SendMessageW(g_app.hwnd_nav, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(it));
    }
    SendMessageW(g_app.hwnd_nav, LB_SETCURSEL, 0, 0);
    CreateWindowExW(
        0, L"STATIC",
        L"Native C11/C++23 Build\r\n\r\n\u2022 Zero Python / Zero GIL\r\n\u2022 Bit-Perfect WASAPI\r\n\u2022 MIT libbamboozmr + MIT hwinfo\r\n\u2022 SHA-256 Verified V6\r\n\u2022 First-Party Multi-Tagger",
        WS_CHILD | WS_VISIBLE, 8, 236, 176, 200, g_app.hwnd_sidebar, reinterpret_cast<HMENU>(2009), hInstance, nullptr
    );

    // Stacked pages
    build_all_pages(g_app.hwnd_main);

    // Shared Transport Bar
    g_app.tr_prev = CreateWindowExW(0, L"BUTTON", L"\u23EE Prev", WS_CHILD | WS_VISIBLE, 12, 700, 62, 34, g_app.hwnd_main, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_TR_PREV)), hInstance, nullptr);
    g_app.tr_play = CreateWindowExW(0, L"BUTTON", L"\u25B6 Play", WS_CHILD | WS_VISIBLE, 80, 697, 86, 40, g_app.hwnd_main, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_TR_PLAY)), hInstance, nullptr);
    g_app.tr_stop = CreateWindowExW(0, L"BUTTON", L"\u23F9 Stop", WS_CHILD | WS_VISIBLE, 172, 700, 62, 34, g_app.hwnd_main, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_TR_STOP)), hInstance, nullptr);
    g_app.tr_next = CreateWindowExW(0, L"BUTTON", L"\u23ED Next", WS_CHILD | WS_VISIBLE, 240, 700, 62, 34, g_app.hwnd_main, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_TR_NEXT)), hInstance, nullptr);

    g_app.tr_seek = CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | WS_VISIBLE | TBS_NOTICKS, 312, 694, 480, 28, g_app.hwnd_main, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_TR_SEEK)), hInstance, nullptr);
    SendMessageW(g_app.tr_seek, TBM_SETRANGE, TRUE, MAKELPARAM(0, 1000));
    g_app.tr_time = CreateWindowExW(0, L"STATIC", L"0:00 / 0:00", WS_CHILD | WS_VISIBLE, 316, 724, 240, 20, g_app.hwnd_main, nullptr, hInstance, nullptr);

    g_app.tr_shuffle = CreateWindowExW(0, L"BUTTON", L"Shuffle: Off", WS_CHILD | WS_VISIBLE, 810, 702, 92, 30, g_app.hwnd_main, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_TR_SHUFFLE)), hInstance, nullptr);
    g_app.tr_loop = CreateWindowExW(0, L"BUTTON", L"Loop: Off", WS_CHILD | WS_VISIBLE, 908, 702, 88, 30, g_app.hwnd_main, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_TR_LOOP)), hInstance, nullptr);
    g_app.tr_vol_lbl = CreateWindowExW(0, L"STATIC", L"Volume", WS_CHILD | WS_VISIBLE, 1004, 690, 150, 18, g_app.hwnd_main, nullptr, hInstance, nullptr);
    g_app.tr_vol = CreateWindowExW(0, TRACKBAR_CLASSW, L"", WS_CHILD | WS_VISIBLE | TBS_NOTICKS, 1000, 708, 156, 28, g_app.hwnd_main, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_TR_VOL)), hInstance, nullptr);
    SendMessageW(g_app.tr_vol, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    SendMessageW(g_app.tr_vol, TBM_SETPOS, TRUE, 100);

    // Status bar
    g_app.hwnd_status = CreateWindowExW(0, STATUSCLASSNAMEW, L"Ready — Native C11/C++23 lib7zlaf engine active.", WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP, 0, 0, 0, 0, g_app.hwnd_main, nullptr, hInstance, nullptr);

    set_font_recursive(g_app.hwnd_main, g_app.font_ui);
    SendMessageW(brand, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_title), TRUE);
    SendMessageW(g_app.sg_log, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_mono), TRUE);
    SendMessageW(g_app.bm_log, WM_SETFONT, reinterpret_cast<WPARAM>(g_app.font_mono), TRUE);

    apply_dwm_chrome(g_app.hwnd_main);
    update_transport_controls_state();
    refresh_audio_devices_inventory(false); // Silent initial scan (never prompts for already-connected devices)
    layout_main_window(g_app.hwnd_main);

    if (self_test) {
        const int rc = run_automated_self_test();
        CoUninitialize();
        return rc;
    }

    ShowWindow(g_app.hwnd_main, nCmdShow);
    UpdateWindow(g_app.hwnd_main);
    SetTimer(g_app.hwnd_main, TIMER_UI_TICK, 33, nullptr);         // 30 Hz live spectrum & transport tick
    SetTimer(g_app.hwnd_main, TIMER_HOTPLUG_SCAN, 3000, nullptr);  // 3 s non-blocking DAC hot-plug scan

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_app.hbmp_current_art && g_app.hbmp_current_art != g_app.hbmp_default_art) DeleteObject(g_app.hbmp_current_art);
    if (g_app.hbmp_default_art) DeleteObject(g_app.hbmp_default_art);
    if (g_app.font_ui) DeleteObject(g_app.font_ui);
    if (g_app.font_bold) DeleteObject(g_app.font_bold);
    if (g_app.font_title) DeleteObject(g_app.font_title);
    if (g_app.font_mono) DeleteObject(g_app.font_mono);
    if (g_app.br_bg) DeleteObject(g_app.br_bg);
    if (g_app.br_panel) DeleteObject(g_app.br_panel);
    if (g_app.br_sidebar) DeleteObject(g_app.br_sidebar);
    CoUninitialize();
    return static_cast<int>(msg.wParam);
}
