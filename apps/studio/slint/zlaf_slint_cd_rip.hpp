#pragma once

// CD rip workstream (0.0.6.1-beta6).
// Slint shell/bridge glue only: controls, progress, and cancellation.
// Sector reads, CTDB, tagging, and file output live in logic/studio_cd_rip.

#include "logic/studio_cd_rip.hpp"
#include "logic/studio_player.hpp"
#include "logic/studio_settings.hpp"
#include "studio_shell.h"

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>

namespace zlaf::slint_bridge {

/** Replace the rip track table from a freshly scanned audio CD. Clears any previous cover bytes. */
void publish_cd_rip_disc(zlaf::slint_ui::StudioShell &ui, const zlaf::studio::CdDiscToc &toc);

/** Clear the rip track table, disc ids, and cover bytes (eject / drive change). */
void clear_cd_rip_disc(zlaf::slint_ui::StudioShell &ui);

/**
 * Cover bytes for the next rip. `device` should match the loaded drive; an empty device
 * applies to whichever disc is ripped. Safe to call from the online-metadata workstream
 * after a disc scan. Bytes are copied.
 */
void set_cd_rip_cover_art(std::string_view device, std::span<const uint8_t> bytes);

/**
 * Wire CD rip controls. Does not register `request-lookup-disc-online`, manual search, or
 * the output-folder Browse... picker; the shell registers those with the shared pickers.
 * `on_queue_changed` refreshes the player queue after optional autoload.
 * `on_disc_ejected` runs after a successful rip that ejected the tray.
 */
void bind_cd_rip_controls(
    slint::ComponentHandle<zlaf::slint_ui::StudioShell> &ui,
    zlaf::studio::PlayerController &player,
    zlaf::studio::AudioQueue &queue,
    zlaf::studio::SettingsStore &store,
    zlaf::studio::UiDispatcher &dispatcher,
    std::function<void()> on_queue_changed,
    std::function<void(const std::string &device)> on_disc_ejected
);

}  // namespace zlaf::slint_bridge
