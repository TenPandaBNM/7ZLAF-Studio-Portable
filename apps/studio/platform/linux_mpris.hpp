#pragma once

#include "logic/studio_dispatcher.hpp"
#include "logic/studio_player.hpp"
#include "logic/studio_types.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace zlaf::studio::platform {

/**
 * Compute deterministic staged cover-art filename for (container_path, art_id)
 * so album virtual tracks sharing an artwork blob stage cover bytes only once
 * under $XDG_RUNTIME_DIR/7zlaf-studio-<pid>/.
 */
std::string mpris_staged_artwork_filename(
    std::string_view container_or_track_path,
    std::string_view art_id,
    std::string_view mime_hint = {}
);

/**
 * Toolkit-free non-blocking Linux MPRIS2 D-Bus service (`org.mpris.MediaPlayer2.zlaf_studio`)
 * over `gio-2.0` (`GDBusConnection`) when compiled on Linux with `ZLAF_HAS_GIO`.
 * Safe no-op stub on Windows or when `ZLAF_HAS_GIO` is unset.
 */
class LinuxMprisBridge {
public:
    LinuxMprisBridge(
        PlayerController *player,
        UiDispatcher *dispatcher,
        std::function<void(const std::string &)> status_reporter = {}
    );
    ~LinuxMprisBridge();

    LinuxMprisBridge(const LinuxMprisBridge &) = delete;
    LinuxMprisBridge &operator=(const LinuxMprisBridge &) = delete;

    void set_default_artwork_bytes(std::vector<uint8_t> png_bytes);
    void set_raise_callback(std::function<void()> on_raise);
    void set_quit_callback(std::function<void()> on_quit);

    bool start();
    bool is_running() const noexcept;

    void on_track_loaded();
    void refresh();
    void emit_seeked(int64_t position_us);
    void close();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace zlaf::studio::platform
