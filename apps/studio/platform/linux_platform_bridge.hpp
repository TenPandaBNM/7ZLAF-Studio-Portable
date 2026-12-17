#pragma once

#include "platform/win_platform_bridge.hpp"

#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace zlaf::studio::platform {

/** True when zenity, kdialog, yad or qarma is on PATH (always false off Linux). */
bool has_native_linux_file_dialog() noexcept;

/** Name of the helper the pickers will run ("zenity", "kdialog", ...), empty if none. */
std::string linux_file_dialog_helper();

/**
 * Blocking helper-process pickers (pipe + fork + execvp + waitpid). Call from a worker
 * thread so the Slint event loop keeps answering compositor pings. Empty on cancel,
 * missing helper, or non-Linux builds.
 */
std::vector<std::string> pick_open_files_linux(
    std::string_view title,
    std::string_view initial_dir,
    const std::vector<FileDialogFilter> &filters,
    bool allow_multiple
);

std::string pick_folder_linux(std::string_view title, std::string_view initial_dir);

std::string pick_save_file_linux(
    std::string_view title,
    std::string_view initial_dir,
    std::string_view default_filename,
    const std::vector<FileDialogFilter> &filters
);

/**
 * Best-effort compositor probe: Wayland sessions are always composited; X11 sessions
 * count as composited only on known compositing desktops (or ZLAF_FORCE_TRANSLUCENT=1).
 */
bool is_linux_compositor_active();

std::filesystem::path resolve_linux_xdg_data_home(std::string_view override_dir = {});

/**
 * Resolve the executable path for XDG `.desktop` Exec= lines.
 * Preference: `$APPIMAGE` (if set and exists) → `hint_path` (if exists) →
 * `/proc/self/exe` (Linux) → empty on failure.
 */
std::filesystem::path resolve_linux_executable_for_xdg(std::string_view hint_path = {});

/**
 * Write user `.desktop` + MIME package under `xdg_data_home`.
 * Prefers `$APPIMAGE`, then a verified executable path; quotes Exec=; uses a
 * backend-neutral Comment. Returns false if no usable executable can be verified.
 */
bool install_user_xdg_integration(
    const std::filesystem::path &xdg_data_home,
    std::string_view executable_path,
    std::span<const uint8_t> optional_icon_png = {}
);

} // namespace zlaf::studio::platform
