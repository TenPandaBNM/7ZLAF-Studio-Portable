#include "slint/zlaf_slint_cd_rip.hpp"

#include "logic/studio_track_readout.hpp"
#include "platform/win_platform_bridge.hpp"
#include "zlaf/zlaf_core.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace zlaf::slint_bridge {
namespace {

std::string ss(const slint::SharedString &value) {
    const char *data = value.data();
    return data ? std::string(data) : std::string{};
}

std::string format_mm_ss(double seconds) {
    if (!(seconds >= 0.0) || seconds > 24.0 * 3600.0) {
        return "--:--";
    }
    const int total = static_cast<int>(seconds + 0.5);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%d:%02d", total / 60, total % 60);
    return buf;
}

std::mutex g_cover_mu;
std::string g_cover_device;
std::vector<uint8_t> g_cover_bytes;

void clear_cover_locked() {
    g_cover_device.clear();
    g_cover_bytes.clear();
}

int parse_offset(std::string_view text) {
    const std::string s = zlaf::studio::trim_ascii(text);
    if (s.empty()) {
        return 0;
    }
    char *end = nullptr;
    const long value = std::strtol(s.c_str(), &end, 10);
    if (end == s.c_str()) {
        return 0;
    }
    return static_cast<int>(std::clamp(value, -4096L, 4096L));
}

std::string profile_name_from_index(int index) {
    if (index == 2) {
        return "Insane";
    }
    if (index == 1) {
        return "Aggressive";
    }
    return "Fast";
}

zlaf::studio::CdRipFormat format_from_index(int index) {
    if (index == 1) {
        return zlaf::studio::CdRipFormat::SevenZlaf;
    }
    if (index == 2) {
        return zlaf::studio::CdRipFormat::Both;
    }
    return zlaf::studio::CdRipFormat::Wav;
}

bool profile_selectable(const zlaf::studio::SettingsStore &store, int format_index) {
    if (format_index == 0) {
        return false;
    }
    const auto spec = zlaf::studio::get_encoder_backend_spec(
        store.get_string("conversion/encoder_backend", ZLAF_BACKEND_V6_STANDARD)
    );
    return spec.supports_profile_selection;
}

void sync_profile_selectable(zlaf::slint_ui::StudioShell &ui, const zlaf::studio::SettingsStore &store) {
    ui.set_cd_profile_selectable(profile_selectable(store, ui.get_cd_output_format_index()));
}

void persist_cd_rip_options(zlaf::slint_ui::StudioShell &ui, zlaf::studio::SettingsStore &store) {
    const int format_index = ui.get_cd_output_format_index();
    const char *format = "wav";
    if (format_index == 1) {
        format = "7zlaf";
    } else if (format_index == 2) {
        format = "both";
    }
    store.set_string("cd/read_mode", ui.get_cd_read_mode_index() == 1 ? "fast" : "secure");
    store.set_string("cd/output_format", format);
    store.set_string("cd/compression_profile", profile_name_from_index(ui.get_cd_profile_index()));
    store.set_int("cd/read_offset_samples", parse_offset(ss(ui.get_cd_read_offset_text())));
    store.set_string("cd_ripper/output_root", ss(ui.get_cd_output_folder()));
    store.set_bool("cd/use_c2", ui.get_cd_use_c2());
    store.set_bool("placeholders/cd_ctdb_var", ui.get_cd_use_ctdb());
    store.set_bool("placeholders/cd_embed_art_var", ui.get_cd_embed_art());
    sync_profile_selectable(ui, store);
    store.save();
}

void refresh_select_all(zlaf::slint_ui::StudioShell &ui) {
    const auto model = ui.get_cd_rip_tracks();
    bool all = model && model->row_count() > 0;
    if (model) {
        for (size_t i = 0; i < model->row_count(); ++i) {
            const auto row = model->row_data(i);
            if (row && row->audio && !row->rip) {
                all = false;
                break;
            }
        }
    }
    ui.set_cd_rip_select_all(all);
}

std::shared_ptr<slint::VectorModel<zlaf::slint_ui::CdRipTrackRow>> empty_tracks() {
    return std::make_shared<slint::VectorModel<zlaf::slint_ui::CdRipTrackRow>>();
}

void append_log(slint::ComponentHandle<zlaf::slint_ui::StudioShell> ui, const std::string &line) {
    if (line.empty()) {
        return;
    }
    // Take ComponentHandle by value so const captures (worker lambdas) can still call setters.
    std::string log = ss(ui->get_cd_rip_log());
    if (!log.empty() && log.back() != '\n') {
        log.push_back('\n');
    }
    log += line;
    if (log.size() > 48000) {
        log.erase(0, log.size() - 48000);
    }
    ui->set_cd_rip_log(slint::SharedString(log));
}

void safe_post(zlaf::studio::UiDispatcher &dispatcher, std::move_only_function<void()> task) {
    try {
        dispatcher.post(std::move(task));
    } catch (...) {
    }
}

struct CdRipSelectionBuilt {
    std::vector<zlaf::studio::CdTrackEntry> disc_tracks;
    std::vector<zlaf::studio::CdRipSelection> selected;
};

CdRipSelectionBuilt read_tracks(zlaf::slint_ui::StudioShell &ui) {
    CdRipSelectionBuilt built;
    const auto model = ui.get_cd_rip_tracks();
    if (!model) {
        return built;
    }
    built.disc_tracks.reserve(model->row_count());
    for (size_t i = 0; i < model->row_count(); ++i) {
        const auto row = model->row_data(i);
        if (!row || !row->audio) {
            continue;
        }
        zlaf::studio::CdTrackEntry track;
        track.track_number = row->number;
        track.start_lba = row->start_lba;
        track.sectors = row->sectors;
        built.disc_tracks.push_back(track);
        if (!row->rip) {
            continue;
        }
        zlaf::studio::CdRipSelection sel;
        sel.track = track;
        sel.title = zlaf::studio::trim_ascii(ss(row->title));
        built.selected.push_back(std::move(sel));
    }
    return built;
}

}  // namespace

void publish_cd_rip_disc(zlaf::slint_ui::StudioShell &ui, const zlaf::studio::CdDiscToc &toc) {
    std::vector<zlaf::slint_ui::CdRipTrackRow> rows;
    rows.reserve(toc.tracks.size());
    for (const auto &track : toc.tracks) {
        zlaf::slint_ui::CdRipTrackRow row{};
        row.rip = true;
        row.audio = true;
        row.number = track.track_number;
        row.start_lba = track.start_lba;
        row.sectors = track.sectors;
        char label[16];
        std::snprintf(label, sizeof(label), "%02d", track.track_number);
        row.track_label = slint::SharedString(label);
        row.duration_label = slint::SharedString(format_mm_ss(track.duration_sec));
        const std::string title = track.title.empty()
                                      ? (std::string("Track ") + label)
                                      : track.title;
        row.title = slint::SharedString(title);
        rows.push_back(std::move(row));
    }
    ui.set_cd_rip_tracks(std::make_shared<slint::VectorModel<zlaf::slint_ui::CdRipTrackRow>>(std::move(rows)));
    ui.set_cd_rip_select_all(!toc.tracks.empty());
    ui.set_cd_rip_device(slint::SharedString(toc.device));
    ui.set_cd_rip_leadout(toc.audio_leadout_lba);
    ui.set_cd_rip_ctdb_toc(slint::SharedString(toc.ctdb_toc));
    ui.set_cd_rip_discid(slint::SharedString(toc.musicbrainz_disc_id));
    ui.set_cd_artist(slint::SharedString(""));
    ui.set_cd_album(slint::SharedString(""));
    ui.set_cd_year(slint::SharedString(""));
    ui.set_cd_rip_meta_status(slint::SharedString("No online disc metadata loaded."));
    {
        std::lock_guard<std::mutex> lock(g_cover_mu);
        clear_cover_locked();
    }
}

void clear_cd_rip_disc(zlaf::slint_ui::StudioShell &ui) {
    ui.set_cd_rip_tracks(empty_tracks());
    ui.set_cd_rip_select_all(false);
    ui.set_cd_rip_device(slint::SharedString(""));
    ui.set_cd_rip_leadout(0);
    ui.set_cd_rip_ctdb_toc(slint::SharedString(""));
    ui.set_cd_rip_discid(slint::SharedString(""));
    ui.set_cd_artist(slint::SharedString(""));
    ui.set_cd_album(slint::SharedString(""));
    ui.set_cd_year(slint::SharedString(""));
    ui.set_cd_rip_meta_status(slint::SharedString("No online disc metadata loaded."));
    ui.set_cd_rip_busy(false);
    ui.set_cd_rip_progress(0);
    ui.set_cd_rip_progress_label(slint::SharedString("Idle"));
    {
        std::lock_guard<std::mutex> lock(g_cover_mu);
        clear_cover_locked();
    }
}

void set_cd_rip_cover_art(std::string_view device, std::span<const uint8_t> bytes) {
    std::lock_guard<std::mutex> lock(g_cover_mu);
    g_cover_device = std::string(device);
    g_cover_bytes.assign(bytes.begin(), bytes.end());
}

void bind_cd_rip_controls(
    slint::ComponentHandle<zlaf::slint_ui::StudioShell> &ui,
    zlaf::studio::PlayerController &player,
    zlaf::studio::AudioQueue &queue,
    zlaf::studio::SettingsStore &store,
    zlaf::studio::UiDispatcher &dispatcher,
    std::function<void()> on_queue_changed,
    std::function<void(const std::string &device)> on_disc_ejected,
    std::function<void *()> owner_hwnd
) {
    const std::string saved_mode = store.get_string("cd/read_mode", "secure");
    ui->set_cd_read_mode_index(zlaf::studio::ascii_iequals(saved_mode, "fast") ? 1 : 0);
    const std::string saved_format = store.get_string("cd/output_format", "wav");
    int format_index = 0;
    if (zlaf::studio::ascii_iequals(saved_format, "7zlaf")) {
        format_index = 1;
    } else if (zlaf::studio::ascii_iequals(saved_format, "both")) {
        format_index = 2;
    }
    ui->set_cd_output_format_index(format_index);
    const std::string saved_profile = store.get_string("cd/compression_profile", "Fast");
    int profile_index = 0;
    if (zlaf::studio::ascii_iequals(saved_profile, "Insane")) {
        profile_index = 2;
    } else if (zlaf::studio::ascii_iequals(saved_profile, "Aggressive")) {
        profile_index = 1;
    }
    ui->set_cd_profile_index(profile_index);
    std::string output = zlaf::studio::trim_ascii(store.get_string("cd_ripper/output_root"));
    if (output.empty()) {
        const auto root = zlaf::studio::u8_to_path(zlaf::studio::default_output_folder(&store)) /
                          zlaf::studio::u8_to_path("7ZLAF CD Rips");
        output = zlaf::studio::path_to_native_u8(root);
    }
    ui->set_cd_output_folder(slint::SharedString(output));
    ui->set_cd_read_offset_text(slint::SharedString(std::to_string(store.get_int("cd/read_offset_samples", 0))));
    ui->set_cd_use_c2(store.get_bool("cd/use_c2", false));
    ui->set_cd_use_ctdb(store.get_bool("placeholders/cd_ctdb_var", false));
    ui->set_cd_embed_art(store.get_bool("placeholders/cd_embed_art_var", true));
    if (!ui->get_cd_rip_tracks() || ui->get_cd_rip_tracks()->row_count() == 0) {
        ui->set_cd_rip_tracks(empty_tracks());
    }
    sync_profile_selectable(*ui, store);

    ui->on_request_cd_rip_options_changed([&ui, &store]() mutable {
        persist_cd_rip_options(*ui, store);
    });
    ui->on_request_cd_rip_browse_output([&ui, &store, owner_hwnd]() mutable {
        if (ui->get_cd_rip_busy()) {
            return;
        }
        const std::string folder = zlaf::studio::platform::pick_folder_win32(
            owner_hwnd ? owner_hwnd() : nullptr,
            "Save ripped tracks",
            ss(ui->get_cd_output_folder())
        );
        if (folder.empty()) {
            ui->set_status_text(slint::SharedString("Output folder browse cancelled"));
            return;
        }
        ui->set_cd_output_folder(slint::SharedString(folder));
        persist_cd_rip_options(*ui, store);
    });
    ui->on_request_cd_rip_toggle([&ui](int index) mutable {
        if (ui->get_cd_rip_busy()) {
            return;
        }
        const auto model = ui->get_cd_rip_tracks();
        if (!model || index < 0 || static_cast<size_t>(index) >= model->row_count()) {
            return;
        }
        auto row = model->row_data(static_cast<size_t>(index));
        if (!row || !row->audio) {
            return;
        }
        row->rip = !row->rip;
        model->set_row_data(static_cast<size_t>(index), *row);
        refresh_select_all(*ui);
    });
    ui->on_request_cd_rip_set_title([&ui](int index, slint::SharedString title) mutable {
        if (ui->get_cd_rip_busy()) {
            return;
        }
        const auto model = ui->get_cd_rip_tracks();
        if (!model || index < 0 || static_cast<size_t>(index) >= model->row_count()) {
            return;
        }
        auto row = model->row_data(static_cast<size_t>(index));
        if (!row) {
            return;
        }
        row->title = std::move(title);
        model->set_row_data(static_cast<size_t>(index), *row);
    });
    ui->on_request_cd_rip_select_all([&ui](bool checked) mutable {
        if (ui->get_cd_rip_busy()) {
            return;
        }
        const auto model = ui->get_cd_rip_tracks();
        if (!model) {
            return;
        }
        for (size_t i = 0; i < model->row_count(); ++i) {
            auto row = model->row_data(i);
            if (!row) {
                continue;
            }
            if (row->audio) {
                row->rip = checked;
            }
            model->set_row_data(i, *row);
        }
        ui->set_cd_rip_select_all(checked);
    });
    ui->on_request_cancel_cd_rip([&ui, &player]() mutable {
        if (!player.has_job("CdRip")) {
            return;
        }
        player.cancel_job("CdRip");
        ui->set_status_text(slint::SharedString("Cancelling CD rip..."));
        ui->set_cd_rip_progress_label(slint::SharedString("Cancelling..."));
        append_log(ui, "Cancel requested. The in-progress track will be discarded.");
    });
    ui->on_request_cd_rip_start([&ui, &player, &queue, &store, &dispatcher, on_queue_changed, on_disc_ejected]() mutable {
        if (player.is_closing()) {
            return;
        }
        if (ui->get_cd_rip_busy() || player.has_job("CdRip")) {
            ui->set_status_text(slint::SharedString("CD rip already running."));
            return;
        }
        if (player.has_job("CdLoad") || player.has_job("CdEject")) {
            ui->set_status_text(slint::SharedString("Wait for the CD scan or eject to finish before ripping."));
            return;
        }
        const auto built = read_tracks(*ui);
        if (built.selected.empty()) {
            ui->set_status_text(slint::SharedString("Select at least one audio track."));
            return;
        }
        const std::string output = zlaf::studio::trim_ascii(ss(ui->get_cd_output_folder()));
        if (output.empty()) {
            ui->set_status_text(slint::SharedString("Choose an output folder first."));
            return;
        }
        const std::string device = zlaf::studio::trim_ascii(ss(ui->get_cd_rip_device()));
        if (device.empty()) {
            ui->set_status_text(slint::SharedString("Scan an audio CD first."));
            return;
        }
        if (player.uses_cd_device(device)) {
            ui->set_status_text(slint::SharedString(
                "Stop direct CD playback on " + device + " before starting a CD rip."
            ));
            return;
        }
        if (ui->get_cd_use_ctdb() && built.selected.size() != built.disc_tracks.size()) {
            ui->set_status_text(slint::SharedString(
                "CTDB whole-disc verification requires all audio tracks. Select all tracks or turn CTDB off."
            ));
            return;
        }

        auto job = std::make_shared<zlaf::studio::CdRipJob>();
        job->device = device;
        job->audio_leadout_lba = ui->get_cd_rip_leadout();
        job->musicbrainz_disc_id = ss(ui->get_cd_rip_discid());
        job->ctdb_toc = ss(ui->get_cd_rip_ctdb_toc());
        job->disc_tracks = built.disc_tracks;
        job->selected = built.selected;
        job->output_root = output;
        job->artist = zlaf::studio::trim_ascii(ss(ui->get_cd_artist()));
        job->album = zlaf::studio::trim_ascii(ss(ui->get_cd_album()));
        job->year = zlaf::studio::trim_ascii(ss(ui->get_cd_year()));
        job->format = format_from_index(ui->get_cd_output_format_index());
        job->fast_read = ui->get_cd_read_mode_index() == 1;
        job->read_offset_samples = parse_offset(ss(ui->get_cd_read_offset_text()));
        job->use_c2 = ui->get_cd_use_c2();
        job->use_ctdb = ui->get_cd_use_ctdb();
        job->save_log = store.get_bool("placeholders/cd_savelog_var", true);
        job->auto_eject = store.get_bool("placeholders/cd_eject_done_var", false);
        job->embed_art = ui->get_cd_embed_art();
        job->sidecar_art = store.get_bool("conversion/sidecar_cover_art", false);
        job->encoder_backend = zlaf::studio::normalize_encoder_backend_id(
            store.get_string("conversion/encoder_backend", ZLAF_BACKEND_V6_STANDARD)
        );
        job->compression_profile = zlaf::studio::resolve_effective_encoder_profile(
            job->encoder_backend,
            profile_name_from_index(ui->get_cd_profile_index())
        );
        {
            std::lock_guard<std::mutex> lock(g_cover_mu);
            const bool device_ok = g_cover_device.empty() ||
                                   zlaf::studio::normalize_optical_device_id(g_cover_device) ==
                                       zlaf::studio::normalize_optical_device_id(device);
            if (device_ok) {
                job->artwork = g_cover_bytes;
            }
        }
        persist_cd_rip_options(*ui, store);

        const bool autoload = store.get_bool("placeholders/cd_autoload_var", true);
        auto outcome = std::make_shared<zlaf::studio::CdRipOutcome>();
        ui->set_cd_rip_busy(true);
        ui->set_cd_rip_log(slint::SharedString(""));
        ui->set_cd_rip_progress(0);
        ui->set_cd_rip_progress_label(slint::SharedString("Starting CD rip..."));
        ui->set_status_text(slint::SharedString("Ripping selected CD tracks from " + device + "..."));

        player.run_job(
            "CdRip",
            [job, outcome, ui, &player, &dispatcher](
                zlaf::studio::CancellationToken &cancel,
                const std::function<void(const std::string &)> &progress,
                std::string &err_out
            ) {
                struct Finish {
                    zlaf::studio::UiDispatcher *dispatcher = nullptr;
                    slint::ComponentHandle<zlaf::slint_ui::StudioShell> ui;
                    zlaf::studio::PlayerController *player = nullptr;
                    ~Finish() {
                        if (dispatcher == nullptr || player == nullptr) {
                            return;
                        }
                        safe_post(*dispatcher, [ui = ui, player = player]() mutable {
                            if (player->is_closing()) {
                                return;
                            }
                            ui->set_cd_rip_busy(false);
                        });
                    }
                } finish{&dispatcher, ui, &player};

                auto report = [&](std::string_view message, int percent, bool log_line) {
                    const std::string msg(message);
                    progress(msg);
                    safe_post(dispatcher, [ui, &player, msg, percent, log_line]() mutable {
                        if (player.is_closing()) {
                            return;
                        }
                        ui->set_cd_rip_progress(static_cast<float>(std::clamp(percent, 0, 100)));
                        ui->set_cd_rip_progress_label(slint::SharedString(std::to_string(percent) + "%  " + msg));
                        if (log_line) {
                            append_log(ui, msg);
                        }
                    });
                };
                if (!zlaf::studio::rip_selected_cd_tracks(*job, cancel, report, *outcome, err_out) &&
                    err_out.empty() && !cancel.is_cancelled()) {
                    err_out = "CD rip failed.";
                }
            },
            [ui, outcome, &queue, on_queue_changed, on_disc_ejected, autoload, device]() mutable {
                ui->set_cd_rip_progress(100);
                ui->set_cd_rip_progress_label(slint::SharedString(outcome->summary));
                ui->set_status_text(slint::SharedString(outcome->summary));
                ui->set_activity_text(slint::SharedString(outcome->summary));
                ui->set_cd_playback_status(slint::SharedString(outcome->summary));
                if (outcome->ejected) {
                    clear_cd_rip_disc(*ui);
                    if (on_disc_ejected) {
                        on_disc_ejected(device);
                    }
                }
                if (autoload && !outcome->created_files.empty()) {
                    queue.add_files(outcome->created_files);
                    if (on_queue_changed) {
                        on_queue_changed();
                    }
                }
            }
        );
    });
}

}  // namespace zlaf::slint_bridge
