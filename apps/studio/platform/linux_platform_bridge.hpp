#pragma once

#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace zlaf::studio::platform {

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
