#pragma once

#include "logic/studio_dispatcher.hpp"
#include "logic/studio_player.hpp"
#include "logic/studio_settings.hpp"
#include "logic/studio_types.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace zlaf::studio::platform {

struct FileDialogFilter {
    std::string label;   /* e.g. "Audio files" */
    std::string pattern; /* e.g. "*.7zlaf;*.wav;*.flac;*.mp3;*.m4a;*.ogg;*.opus" */
};

/* Windows OS & DWM telemetry / window styling helpers (safe stubs on non-Windows) */
bool windows_mica_supported() noexcept;
bool is_windows_high_contrast() noexcept;
bool is_windows_remote_session() noexcept;
bool is_windows_dark_app_theme() noexcept;
std::string windows_os_display_label();

/* Win32 UTF-16 process / CLI / Explorer drag-and-drop helpers (zero <windows.h> needed in UI TUs) */
void pin_win32_dll_directory();
std::filesystem::path get_win32_executable_dir();
std::vector<std::string> get_win32_command_line_args_utf8();
void enable_win32_file_drop(void *hwnd, bool enable);
std::vector<std::string> extract_win32_dropped_files(uint64_t wparam_hdrop);

/**
 * Apply Windows 11 DWM immersive dark title-bar, Mica backdrop (with Win10 / RDP fallback),
 * and optional layered window alpha (`opacity_percent` in [40..100], applied when `layered_alpha` is true).
 * Returns empty string on success or diagnostic warning string if DWM attribute failed.
 */
std::string apply_win32_window_chrome(
    void *hwnd,
    bool dark,
    std::optional<bool> mica,
    bool layered_alpha = false,
    int opacity_percent = 100
);

/** Which DWM path supplies the blur behind translucent client pixels. */
enum class AeroGlassTier : uint8_t {
    Off = 0,          /* disabled by the user */
    Unavailable,      /* composition off, high contrast, RDP, or non-Windows */
    VistaBlurBehind,  /* Vista / 7: DwmEnableBlurBehindWindow blurs natively */
    Win10AccentBlur,  /* Windows 10: SetWindowCompositionAttribute ACCENT_ENABLE_BLURBEHIND */
    Win11Backdrop,    /* Windows 11 22H2+: DWMWA_SYSTEMBACKDROP_TYPE (Acrylic, or Mica if preferred) */
    TransparentOnly,  /* Windows 8 / 8.1: glass sheet without blur */
};

struct AeroGlassResult {
    bool active = false;
    AeroGlassTier tier = AeroGlassTier::Off;
    std::string detail;
};

std::string_view aero_glass_tier_label(AeroGlassTier tier) noexcept;

/**
 * Vista / 7 Aero glass: extend the DWM frame into the whole client area
 * (DwmExtendFrameIntoClientArea, MARGINS -1) and enable DwmEnableBlurBehindWindow so
 * client pixels the renderer leaves translucent show the blurred desktop. Windows 8+
 * dropped the blur from blur-behind, so the nearest successor is layered on top
 * (Win10 accent blur, Win11 Acrylic / Mica backdrop). `enable=false` restores the
 * per-pixel-alpha state winit sets up for transparent surfaces.
 */
AeroGlassResult apply_win32_aero_glass(void *hwnd, bool enable, bool prefer_mica = false);

/**
 * Set the Win32 caption (ICON_SMALL) and Alt+Tab/taskbar (ICON_BIG) icons from
 * the EXE's RT_ICON resource 101 (`apps/studio/win32/zlaf_studio.rc`). No-op
 * when hwnd is null/invalid or the resource is missing. Safe stub off Windows.
 */
void apply_win32_app_icon(void *hwnd);

std::vector<MonitorWorkArea> enumerate_win32_monitors();

/* Native COM IFileOpenDialog / IFileSaveDialog UTF-16 longPathAware pickers */
std::vector<std::string> pick_open_files_win32(
    void *owner_hwnd,
    std::string_view title,
    std::string_view initial_dir,
    const std::vector<FileDialogFilter> &filters,
    bool allow_multi_select = false
);

std::string pick_save_file_win32(
    void *owner_hwnd,
    std::string_view title,
    std::string_view initial_path,
    std::string_view default_ext,
    const std::vector<FileDialogFilter> &filters
);

std::string pick_folder_win32(
    void *owner_hwnd,
    std::string_view title,
    std::string_view initial_dir
);

/**
 * Decode PNG / JPEG / BMP / GIF / WebP / ICO / 7ZART bytes into toolkit-free RGBA8888 buffer
 * using Windows Imaging Component (WIC) + zlaf_decode_7zart_buffer.
 */
bool decode_image_bytes_rgba(std::span<const uint8_t> bytes, RgbaImageBuffer &out);

/**
 * Pure Win32 / WinRT System Media Transport Controls (SMTC) + Explorer ITaskbarList3
 * thumbnail transport buttons + taskbar job progress bar bridge.
 * Zero Qt or Ultimate++ headers so anyHWND-backed desktop frontend can attach directly.
 */
class WinPlatformBridge {
public:
    WinPlatformBridge(
        PlayerController *player,
        UiDispatcher *dispatcher,
        std::function<void(const std::string &)> status_reporter = {}
    );
    ~WinPlatformBridge();

    WinPlatformBridge(const WinPlatformBridge &) = delete;
    WinPlatformBridge &operator=(const WinPlatformBridge &) = delete;

    void set_default_artwork_bytes(std::vector<uint8_t> png_bytes);

    bool attach(void *hwnd);
    bool is_attached() const noexcept;

    /**
     * Hook into TopWindow::WindowProc / WndProc.
     * Handles TaskbarButtonCreated, WM_COMMAND (THBN_CLICKED), WM_APPCOMMAND, and media keys.
     * Returns true if consumed (`*out_result` populated).
     */
    bool handle_wndproc(
        void *hwnd,
        uint32_t msg,
        uint64_t wparam,
        int64_t lparam,
        int64_t *out_result
    );

    void on_track_loaded();
    void refresh();

    /** Update Explorer taskbar button progress bar for long conversion / batch / CD rip jobs. */
    void set_taskbar_progress(
        uint64_t completed,
        uint64_t total,
        bool active,
        bool indeterminate = false,
        bool error_state = false
    );

    void close();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace zlaf::studio::platform
