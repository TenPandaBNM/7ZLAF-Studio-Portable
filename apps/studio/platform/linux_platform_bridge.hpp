#pragma once

#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace zlaf::studio::platform {

std::filesystem::path resolve_linux_xdg_data_home(std::string_view override_dir = {});

bool install_user_xdg_integration(
    const std::filesystem::path &xdg_data_home,
    std::string_view executable_path,
    std::span<const uint8_t> optional_icon_png = {}
);

} // namespace zlaf::studio::platform
