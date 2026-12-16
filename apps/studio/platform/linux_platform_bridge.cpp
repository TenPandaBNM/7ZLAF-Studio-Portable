#include "platform/linux_platform_bridge.hpp"
#include "logic/studio_json.hpp"
#include "logic/studio_types.hpp"

#include <cstdlib>
#include <fstream>
#include <system_error>

namespace zlaf::studio::platform {

namespace {

std::string getenv_str(const char *name) {
#ifdef _WIN32
    char *buf = nullptr;
    size_t sz = 0;
    if (_dupenv_s(&buf, &sz, name) == 0 && buf) {
        std::string out(buf);
        std::free(buf);
        return out;
    }
    return {};
#else
    const char *v = std::getenv(name);
    return v ? std::string(v) : std::string{};
#endif
}

} // namespace

std::filesystem::path resolve_linux_xdg_data_home(std::string_view override_dir) {
    const std::string ov = trim_ascii(override_dir);
    if (!ov.empty()) {
        return u8_to_path(ov).lexically_normal();
    }
    const std::string env_xdg = trim_ascii(getenv_str("XDG_DATA_HOME"));
    if (!env_xdg.empty()) {
        const auto p = u8_to_path(env_xdg);
        if (p.is_absolute()) return p.lexically_normal();
    }
    const std::string home = trim_ascii(getenv_str("HOME"));
    if (!home.empty()) {
        return (u8_to_path(home) / ".local" / "share").lexically_normal();
    }
    return std::filesystem::path(".local/share");
}

bool install_user_xdg_integration(
    const std::filesystem::path &xdg_data_home,
    std::string_view executable_path,
    std::span<const uint8_t> optional_icon_png
) {
    if (xdg_data_home.empty()) return false;
    std::error_code ec;
    const auto apps_dir = xdg_data_home / "applications";
    const auto mime_dir = xdg_data_home / "mime" / "packages";
    const auto icons_dir = xdg_data_home / "icons" / "hicolor" / "256x256" / "apps";
    std::filesystem::create_directories(apps_dir, ec);
    std::filesystem::create_directories(mime_dir, ec);
    std::filesystem::create_directories(icons_dir, ec);

    if (!optional_icon_png.empty()) {
        const auto icon_dst = icons_dir / "com.github.TenPandaBNM.ZLAFStudio.png";
        std::ofstream iofs(icon_dst, std::ios::binary | std::ios::trunc);
        if (iofs) {
            iofs.write(
                reinterpret_cast<const char *>(optional_icon_png.data()),
                static_cast<std::streamsize>(optional_icon_png.size())
            );
        }
    }

    std::string exec_target = trim_ascii(getenv_str("APPIMAGE"));
    if (exec_target.empty()) {
        exec_target = trim_ascii(executable_path);
    }
    std::string escaped_exec;
    escaped_exec.reserve(exec_target.size() + 4);
    for (char c : exec_target) {
        if (c == '"') escaped_exec += "\\\"";
        else escaped_exec.push_back(c);
    }

    const auto desktop_path = apps_dir / "com.github.TenPandaBNM.ZLAFStudio.desktop";
    {
        std::ofstream df(desktop_path, std::ios::binary | std::ios::trunc);
        if (!df) return false;
        const std::string desktop_body =
            "[Desktop Entry]\n"
            "Type=Application\n"
            "Version=1.0\n"
            "Name=7ZLAF Studio\n"
            "GenericName=Lossless Audio Player & CD Ripper\n"
            "Comment=Play, rip and encode lossless .7ZLAF audio on native Wayland\n"
            "Exec=\"" + escaped_exec + "\" %F\n"
            "Icon=com.github.TenPandaBNM.ZLAFStudio\n"
            "Terminal=false\n"
            "Categories=AudioVideo;Audio;Player;Recorder;\n"
            "MimeType=application/x-7zlaf;audio/x-7zlaf;audio/flac;audio/wav;audio/mpeg;audio/ogg;\n"
            "StartupWMClass=com.github.TenPandaBNM.ZLAFStudio\n";
        df.write(desktop_body.data(), static_cast<std::streamsize>(desktop_body.size()));
        df.flush();
        if (!df) return false;
    }
    std::filesystem::permissions(
        desktop_path,
        std::filesystem::perms::owner_exec,
        std::filesystem::perm_options::add,
        ec
    );

    const auto mime_xml_path = mime_dir / "com.github.TenPandaBNM.ZLAFStudio.xml";
    {
        std::ofstream mf(mime_xml_path, std::ios::binary | std::ios::trunc);
        if (!mf) return false;
        static constexpr std::string_view kMimeXml =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<mime-info xmlns=\"http://www.freedesktop.org/standards/shared-mime-info\">\n"
            "  <mime-type type=\"application/x-7zlaf\">\n"
            "    <comment>7ZLAF Lossless Audio</comment>\n"
            "    <magic priority=\"80\">\n"
            "      <match type=\"string\" offset=\"0\" value=\"7ZLAF\"/>\n"
            "    </magic>\n"
            "    <glob pattern=\"*.7zlaf\"/>\n"
            "    <glob pattern=\"*.7ZLAF\"/>\n"
            "    <icon name=\"com.github.TenPandaBNM.ZLAFStudio\"/>\n"
            "  </mime-type>\n"
            "</mime-info>\n";
        mf.write(kMimeXml.data(), static_cast<std::streamsize>(kMimeXml.size()));
        mf.flush();
        if (!mf) return false;
    }

    return true;
}

} // namespace zlaf::studio::platform
