#include "upp/zlaf_upp_pages.hpp"
#include "zlaf_upp_embedded_assets.hpp"

#include <chrono>
#include <climits>
#include <ctime>
#include <fstream>
#include <set>
#include <system_error>
#include <thread>

namespace zlaf::upp {

namespace {

using namespace zlaf::studio;

std::string utc_iso_timestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm tm_utc{};
#ifdef _WIN32
    gmtime_s(&tm_utc, &now);
#else
    gmtime_r(&now, &tm_utc);
#endif
    char buf[64]{};
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm_utc);
    return buf;
}

std::string local_compact_timestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm tm_loc{};
#ifdef _WIN32
    localtime_s(&tm_loc, &now);
#else
    localtime_r(&now, &tm_loc);
#endif
    char buf[64]{};
    std::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &tm_loc);
    return buf;
}

std::string sanitize_filename_part(std::string_view raw) {
    char buf[160]{};
    const std::string s(raw);
    if (zlaf_sanitize_path_component(s.c_str(), buf, sizeof(buf)) == ZLAF_OK && buf[0] != '\0') {
        return buf;
    }
    std::string out = trim_ascii(raw);
    for (char &c : out) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20u || c == '<' || c == '>' || c == ':' || c == '"' ||
            c == '/' || c == '\\' || c == '|' || c == '?' || c == '*') {
            c = '_';
        }
    }
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    return trim_ascii(out);
}

std::string cd_album_subfolder_name(std::string_view album, std::string_view disc_id) {
    std::string base = sanitize_filename_part(album);
    if (base.empty()) {
        const std::string did = sanitize_filename_part(disc_id);
        if (!did.empty()) {
            base = "Unknown Album (" + did + ")";
        } else {
            base = "Unknown Album (" + local_compact_timestamp() + ")";
        }
    }
    return base;
}

std::string cd_rip_track_filename(int track_num, bool is_7zlaf, std::string_view title) {
    const char *ext = is_7zlaf ? ".7ZLAF" : ".wav";
    const std::string clean_title = sanitize_filename_part(title);
    char num_buf[16]{};
    std::snprintf(num_buf, sizeof(num_buf), "%02d", track_num);
    if (!clean_title.empty()) {
        return std::string(num_buf) + " - " + clean_title + ext;
    }
    return "Track " + std::string(num_buf) + ext;
}

std::string build_tags_json_compact(const std::map<std::string, std::string> &tags) {
    JsonObject obj;
    for (const auto &[k, v] : tags) {
        const std::string tv = trim_ascii(v);
        if (!tv.empty()) obj[k] = JsonValue(tv);
    }
    return serialize_json(JsonValue(std::move(obj)), false);
}

std::vector<uint8_t> read_binary_file(const std::filesystem::path &p, bool *ok_out = nullptr) {
    std::ifstream ifs(p, std::ios::binary | std::ios::ate);
    if (!ifs) {
        if (ok_out) *ok_out = false;
        return {};
    }
    const auto sz = ifs.tellg();
    if (sz <= 0) {
        if (ok_out) *ok_out = (sz == 0);
        return {};
    }
    std::vector<uint8_t> out(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    ifs.read(reinterpret_cast<char *>(out.data()), sz);
    if (ok_out) *ok_out = static_cast<bool>(ifs);
    return ifs ? out : std::vector<uint8_t>{};
}

bool load_audio_disc_blocking(
    const std::string &device,
    CancellationToken &cancel,
    const std::function<void(const std::string &)> &progress,
    CdDiscToc &out_toc,
    std::string &err_out
) {
    std::string busy;
    if (!try_claim_optical_drive(device, "load audio CD", &busy)) {
        err_out = "Optical drive " + device + " is busy (" + busy + "). Stop or finish that operation first.";
        return false;
    }
    auto release_guard = [&]() {
        release_optical_drive(device, "load audio CD");
    };

    int32_t st = 0;
    char derr[512]{};
    if (zlaf_cd_drive_status(device.c_str(), &st, derr, sizeof(derr)) != ZLAF_OK) {
        release_guard();
        err_out = derr[0] ? std::string(derr) : ("Cannot open optical drive " + device + ".");
        return false;
    }

    if (st != ZLAF_CD_STATUS_DISC_READY) {
        progress("Closing optical drive " + device + "...");
        derr[0] = '\0';
        const int tray_rc = zlaf_cd_tray_control(device.c_str(), 0, derr, sizeof(derr));
        if (tray_rc != ZLAF_OK) {
            release_guard();
            err_out = "Could not close the tray on " + device + " (" +
                      (derr[0] ? std::string(derr) : std::string(zlaf_status_message(tray_rc))) +
                      "). Close the tray manually, insert an audio CD, then retry Load/Scan.";
            return false;
        }
    }

    progress("Waiting for an audio CD in " + device + "...");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    std::string last_toc_err;
    while (std::chrono::steady_clock::now() < deadline) {
        if (cancel.is_cancelled()) {
            release_guard();
            return false;
        }
        st = 0;
        if (zlaf_cd_drive_status(device.c_str(), &st, derr, sizeof(derr)) == ZLAF_OK &&
            st == ZLAF_CD_STATUS_DISC_READY) {
            zlaf_cd_toc_t raw{};
            if (zlaf_cd_read_toc(device.c_str(), &raw, derr, sizeof(derr)) == ZLAF_OK && raw.audio_track_count > 0) {
                out_toc = CdDiscToc{};
                out_toc.device = device;
                out_toc.audio_leadout_lba = raw.audio_leadout_lba;
                out_toc.raw_leadout_lba = raw.raw_leadout_lba;
                out_toc.musicbrainz_disc_id = raw.musicbrainz_disc_id;
                out_toc.cddb_disc_id = raw.cddb_disc_id;
                out_toc.ctdb_toc = raw.ctdb_toc;
                for (int i = 0; i < raw.track_count; ++i) {
                    if (raw.tracks[i].is_data) continue;
                    out_toc.tracks.push_back(CdTrackEntry{
                        raw.tracks[i].track_number,
                        raw.tracks[i].start_lba,
                        raw.tracks[i].sectors,
                        raw.tracks[i].duration_sec,
                        {}
                    });
                }
                release_guard();
                return true;
            }
            last_toc_err = derr;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(450));
    }
    release_guard();
    err_out = "Timed out waiting for an audio CD in " + device + "." +
              (last_toc_err.empty() ? " No disc became ready." : (" Last TOC error: " + last_toc_err));
    return false;
}

std::string build_audio_open_filter_pattern(bool exclude_7zlaf) {
    std::string pat;
    for (const auto &ext : supported_audio_extensions()) {
        if (exclude_7zlaf && ascii_iequals(ext, ".7zlaf")) continue;
        if (!pat.empty()) pat.push_back(';');
        pat += "*" + ext;
    }
    return pat;
}

std::string norm_fold_ascii(std::string_view s) {
    std::string out;
    bool prev_ws = true;
    for (char c : s) {
        if (static_cast<unsigned char>(c) <= 0x20u) {
            if (!prev_ws) {
                out.push_back(' ');
                prev_ws = true;
            }
        } else {
            out.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c);
            prev_ws = false;
        }
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

} // namespace

/* ================= UppManualSearchPanel ================= */

UppManualSearchPanel::UppManualSearchPanel(
    PlayerController *player,
    std::string mode,
    std::function<void(const OnlineMetadataCandidate &, const std::vector<uint8_t> &)> on_apply,
    std::function<std::string()> default_query_fn,
    std::function<const CdDiscToc *()> toc_fn,
    std::function<bool()> embed_art_fn
) : AeroCardPane(false),
    player_(player),
    mode_(std::move(mode)),
    on_apply_(std::move(on_apply)),
    default_query_fn_(std::move(default_query_fn)),
    toc_fn_(std::move(toc_fn)),
    embed_art_fn_(std::move(embed_art_fn)) {

    info_lbl_.SetLabel(
        "Manual online search queries metadata/artwork catalogues only (never uploads audio) "
        "and never applies the first hit automatically. Select a result to preview, then click Apply selected result."
    );
    Add(info_lbl_);

    query_edit_.NullText("Enter artist, album, or track title to search online...");
    query_edit_.WhenEnter = [this]() { run_search(); };
    Add(query_edit_);

    if (mode_ == "cd") {
        provider_combo_.Add("cd_all", "iTunes + CD TOC Sources");
        provider_combo_.Add("itunes", "iTunes Albums");
        provider_combo_.Add("musicbrainz", "MusicBrainz + Cover Art Archive");
        provider_combo_.Add("cd_toc", "CD TOC Providers");
    } else {
        provider_combo_.Add("itunes", "iTunes");
        provider_combo_.Add("musicbrainz", "MusicBrainz + Cover Art Archive");
    }
    provider_combo_.SetIndex(0);
    Add(provider_combo_);

    search_btn_.SetLabel("Search online");
    search_btn_.WhenAction = [this]() { run_search(); };
    Add(search_btn_);

    results_list_.AddColumn("Candidate");
    results_list_.NoHeader();
    results_list_.WhenSel = [this]() { on_selection_changed(); };
    Add(results_list_);

    Add(preview_art_);
    preview_text_.SetLabel("No result selected.");
    Add(preview_text_);

    apply_btn_.SetLabel("Apply selected result");
    apply_btn_.Disable();
    apply_btn_.WhenAction = [this]() { apply_selected(); };
    Add(apply_btn_);
}

void UppManualSearchPanel::apply_theme(const UppAeroPalette &pal) {
    set_palette(pal);
    info_lbl_.SetInk(pal.text_muted);
    preview_text_.SetInk(pal.text_primary);
    search_btn_.SetImage(render_svg_icon_transparent(assets::kSvgSearch_cstr(), 14, pal.text_primary));
    apply_btn_.SetImage(render_svg_icon_transparent(assets::kSvgSave_cstr(), 14, pal.accent));
}

void UppManualSearchPanel::Layout() {
    const Upp::Size sz = GetSize();
    const int pad = 10;
    const int w = std::max(100, sz.cx - 2 * pad);
    int y = 8;

    info_lbl_.SetRect(pad, y, w, 32);
    y += 36;

    const int btn_w = 120;
    const int prov_w = std::min(220, std::max(120, w / 3));
    const int q_w = std::max(80, w - prov_w - btn_w - 12);
    query_edit_.SetRect(pad, y, q_w, 24);
    provider_combo_.SetRect(pad + q_w + 6, y, prov_w, 24);
    search_btn_.SetRect(pad + q_w + prov_w + 12, y, btn_w, 24);
    y += 30;

    results_list_.SetRect(pad, y, w, 92);
    y += 98;

    preview_art_.SetRect(pad, y, 88, 88);
    preview_text_.SetRect(pad + 98, y, std::max(60, w - 98), 88);
    y += 94;

    apply_btn_.SetRect(pad, y, w, 26);
}

void UppManualSearchPanel::seed_default_query_if_empty() {
    if (trim_ascii(to_std(query_edit_.GetData())).empty() && default_query_fn_) {
        const std::string s = trim_ascii(default_query_fn_());
        if (!s.empty()) query_edit_.SetData(to_upp(s));
    }
}

void UppManualSearchPanel::clear_results(std::string_view message) {
    ++preview_token_;
    candidates_.clear();
    current_preview_art_.clear();
    results_list_.Clear();
    preview_art_.set_image(Upp::Image());
    set_plain_label(preview_text_, message);
    update_buttons();
}

void UppManualSearchPanel::update_buttons() {
    if (!player_) return;
    const bool busy = player_->has_job("Task");
    query_edit_.Enable(!busy);
    provider_combo_.Enable(!busy);
    search_btn_.Enable(!busy);
    results_list_.Enable(!busy);
    const int row = results_list_.GetCursor();
    apply_btn_.Enable(!busy && row >= 0 && row < static_cast<int>(candidates_.size()));
}

std::string UppManualSearchPanel::format_candidate_row(const OnlineMetadataCandidate &c, std::string_view mode) {
    std::string out = "[" + (c.source.empty() ? std::string("Online") : c.source) + "]";
    if (!c.artist.empty()) out += " " + c.artist;
    if (mode == "single" && !c.title.empty()) {
        out += " \xE2\x80\x94 " + c.title;
    }
    if (!c.album.empty()) {
        out += " (" + c.album + (c.year.empty() ? "" : (", " + c.year)) + ")";
    } else if (!c.year.empty()) {
        out += " (" + c.year + ")";
    }
    return out;
}

void UppManualSearchPanel::run_search() {
    if (!player_) return;
    const std::string q = trim_ascii(to_std(query_edit_.GetData()));
    const std::string prov = to_std(provider_combo_.GetKey(std::max(0, provider_combo_.GetIndex())));
    const CdDiscToc *toc_ptr = toc_fn_ ? toc_fn_() : nullptr;
    if (prov != "cd_toc" && q.empty()) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "Enter an artist, title, or album search query first.";
        });
        return;
    }
    if (prov == "cd_toc" && (!toc_ptr || toc_ptr->tracks.empty())) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "Scan an audio CD before searching CD TOC providers.";
        });
        return;
    }

    const std::optional<CdDiscToc> toc_copy = toc_ptr ? std::optional<CdDiscToc>(*toc_ptr) : std::nullopt;
    auto holder = std::make_shared<std::vector<OnlineMetadataCandidate>>();
    const std::string mode = mode_;

    player_->run_job(
        "Task",
        [q, prov, mode, toc_copy, holder](CancellationToken &cancel, const auto &progress, std::string &) {
            *holder = search_online_metadata(q, mode, prov, toc_copy ? &(*toc_copy) : nullptr, cancel, progress);
        },
        [this, holder]() {
            candidates_ = std::move(*holder);
            current_preview_art_.clear();
            results_list_.Clear();
            for (const auto &c : candidates_) {
                results_list_.Add(to_upp_display(format_candidate_row(c, mode_)));
            }
            preview_art_.set_image(Upp::Image());
            if (!candidates_.empty()) {
                preview_text_.SetLabel(to_upp(
                    "Found " + std::to_string(candidates_.size()) +
                    " result(s). Select a result to preview metadata and cover art, then click Apply selected result."
                ));
            } else {
                preview_text_.SetLabel("No matching online results were found.");
            }
            update_buttons();
        }
    );
}

void UppManualSearchPanel::on_selection_changed() {
    const int tok = ++preview_token_;
    current_preview_art_.clear();
    const int row = results_list_.GetCursor();
    if (row < 0 || row >= static_cast<int>(candidates_.size())) {
        preview_text_.SetLabel("No result selected.");
        preview_art_.set_image(Upp::Image());
        update_buttons();
        return;
    }

    const auto &cand = candidates_[static_cast<size_t>(row)];
    const std::string summary =
        "Source: " + cand.source +
        "\nArtist: " + (cand.artist.empty() ? "(none)" : cand.artist) +
        "\nAlbum: " + (cand.album.empty() ? "(none)" : cand.album) +
        "\nTitle: " + (cand.title.empty() ? "(none)" : cand.title) +
        "\nYear: " + (cand.year.empty() ? "(none)" : cand.year);
    set_plain_label(preview_text_, summary);

    const bool want_art = !embed_art_fn_ || embed_art_fn_();
    if (!want_art || (cand.art_bytes.empty() && cand.art_urls.empty())) {
        preview_art_.set_image(Upp::Image());
        update_buttons();
        return;
    }

    if (!cand.art_bytes.empty()) {
        current_preview_art_ = cand.art_bytes;
        preview_art_.set_image(decode_upp_image_from_bytes(current_preview_art_));
        update_buttons();
        return;
    }

    const auto urls = cand.art_urls;
    auto art_holder = std::make_shared<std::vector<uint8_t>>();
    player_->run_job(
        "ManualArtPreview",
        [urls, art_holder](CancellationToken &cancel, const auto &, std::string &) {
            *art_holder = download_first_available_artwork(urls, cancel);
        },
        [this, tok, row, art_holder]() {
            if (tok != preview_token_ || results_list_.GetCursor() != row) return;
            current_preview_art_ = *art_holder;
            if (row >= 0 && row < static_cast<int>(candidates_.size())) {
                candidates_[static_cast<size_t>(row)].art_bytes = current_preview_art_;
            }
            preview_art_.set_image(decode_upp_image_from_bytes(current_preview_art_));
            update_buttons();
        }
    );
}

void UppManualSearchPanel::apply_selected() {
    const int row = results_list_.GetCursor();
    if (row < 0 || row >= static_cast<int>(candidates_.size())) return;
    if (on_apply_) {
        on_apply_(candidates_[static_cast<size_t>(row)], current_preview_art_);
    }
}

/* ================= UppDiscPage ================= */

UppDiscPage::UppDiscPage(
    PlayerController *player,
    PageSettingsAccess access,
    std::function<void(const std::vector<std::string> &)> add_files_to_queue,
    std::function<void(
        const CdDiscToc &,
        const OnlineMetadataCandidate *,
        const std::vector<uint8_t> &
    )> play_cd_tracks,
    std::function<void(
        const CdDiscToc &,
        const OnlineMetadataCandidate *,
        const std::vector<uint8_t> &,
        bool
    )> sync_cd_queue,
    std::function<void(const std::string &)> remove_cd_queue,
    std::function<void()> on_disc_state_changed
) : player_(player),
    access_(std::move(access)),
    add_files_to_queue_(std::move(add_files_to_queue)),
    play_cd_tracks_(std::move(play_cd_tracks)),
    sync_cd_queue_(std::move(sync_cd_queue)),
    remove_cd_queue_(std::move(remove_cd_queue)),
    on_disc_state_changed_(std::move(on_disc_state_changed)),
    manual_search_(
        player,
        "cd",
        [this](const OnlineMetadataCandidate &c, const std::vector<uint8_t> &art) { apply_manual_metadata(c, art); },
        [this]() {
            std::string q = trim_ascii(to_std(artist_entry_.GetData()));
            const std::string alb = trim_ascii(to_std(album_entry_.GetData()));
            if (!alb.empty()) {
                if (!q.empty()) q.push_back(' ');
                q += alb;
            }
            return q;
        },
        [this]() -> const CdDiscToc * { return toc_ ? &(*toc_) : nullptr; },
        [this]() { return !access_.get_toggle || access_.get_toggle("cd_embed_art_var"); }
    ) {

    Add(card_);

    title_lbl_.SetLabel("CD ripper");
    title_lbl_.SetFont(Upp::StdFont(16).Bold());
    card_.Add(title_lbl_);

    notice_lbl_.SetLabel(
        "Scan an audio CD to rip selected tracks to WAV or verified lossless .7ZLAF container "
        "(Settings > Conversion chooses V5/V6 encoder provenance; direct CD playback is available in Music player). "
        "Secure mode (default) re-reads and verifies sectors; Fast / Burst mode reads in one pass with no redundant re-reads. "
        "C2 error-pointer reads use Windows SCSI pass-through on compatible drives, and unrecoverable sector errors stop without concealment."
    );
    card_.Add(notice_lbl_);

    drive_lbl_.SetLabel("Optical drive");
    card_.Add(drive_lbl_);
    drives_.WhenAction = [this]() {
        detected_signature_.clear();
        monitor_error_.clear();
        clear_disc();
    };
    card_.Add(drives_);

    read_mode_lbl_.SetLabel("CD read mode");
    read_mode_.Add("secure", "Secure (re-read & verify sectors)");
    read_mode_.Add("fast", "Fast / Burst (1-pass, no re-reads - not verified)");
    read_mode_.SetData(to_upp(access_.store ? access_.store->get_string("cd/read_mode", "secure") : "secure"));
    if (read_mode_.GetIndex() < 0) read_mode_.SetIndex(0);
    read_mode_.WhenAction = [this]() {
        if (access_.store) {
            access_.store->set_string("cd/read_mode", selected_read_mode());
            access_.store->save();
        }
        update_format_ui();
    };
    card_.Add(read_mode_lbl_);
    card_.Add(read_mode_);

    output_format_lbl_.SetLabel("Output format");
    output_format_.Add("wav", "WAV (uncompressed PCM)");
    output_format_.Add("7zlaf", ".7ZLAF (verified lossless container)");
    output_format_.SetData(to_upp(access_.store ? access_.store->get_string("cd/output_format", "wav") : "wav"));
    if (output_format_.GetIndex() < 0) output_format_.SetIndex(0);
    output_format_.WhenAction = [this]() {
        if (access_.store) {
            access_.store->set_string("cd/output_format", selected_output_format());
            access_.store->save();
        }
        update_format_ui();
    };
    card_.Add(output_format_lbl_);
    card_.Add(output_format_);

    profile_lbl_.SetLabel("Compression profile (.7ZLAF)");
    profile_.Add("Fast", "Fast");
    profile_.Add("Aggressive", "Aggressive");
    profile_.Add("Insane", "Insane");
    profile_.SetData(to_upp(access_.store ? access_.store->get_string("cd/compression_profile", "Fast") : "Fast"));
    if (profile_.GetIndex() < 0) profile_.SetIndex(0);
    profile_.WhenAction = [this]() {
        if (access_.store) {
            access_.store->set_string("cd/compression_profile", to_std(profile_.GetValue()));
            access_.store->save();
        }
        update_format_ui();
    };
    card_.Add(profile_lbl_);
    card_.Add(profile_);

    output_lbl_.SetLabel("Save WAV tracks to");
    const std::string def_root = path_to_native_u8(u8_to_path(default_output_folder(access_.store)) / "7ZLAF CD Rips");
    const std::string saved_root = access_.store ? access_.store->get_string("cd_ripper/output_root", def_root) : def_root;
    output_edit_.SetData(to_upp(saved_root));
    output_edit_.WhenAction = [this]() {
        if (access_.store) {
            access_.store->set_string("cd_ripper/output_root", trim_ascii(to_std(output_edit_.GetData())));
        }
    };
    output_edit_.WhenEnter = [this]() {
        if (access_.store) {
            access_.store->set_string("cd_ripper/output_root", trim_ascii(to_std(output_edit_.GetData())));
            access_.store->save();
        }
    };
    browse_output_btn_.SetLabel("Browse...");
    browse_output_btn_.WhenAction = [this]() {
        void *hwnd = access_.owner_hwnd ? access_.owner_hwnd() : nullptr;
        const std::string picked = pick_folder_dialog(hwnd, "Save ripped tracks", default_output_folder(access_.store));
        if (!picked.empty()) {
            output_edit_.SetData(to_upp(picked));
            if (access_.store) {
                access_.store->set_string("cd_ripper/output_root", picked);
                access_.store->save();
            }
        }
    };
    card_.Add(output_lbl_);
    card_.Add(output_edit_);
    card_.Add(browse_output_btn_);

    offset_lbl_.SetLabel("Drive read offset (samples)");
    read_offset_spin_.MinMax(-4096, 4096);
    read_offset_spin_.SetData(access_.store ? access_.store->get_int("cd/read_offset_samples", 0) : 0);
    read_offset_spin_.WhenAction = [this]() {
        if (access_.store) {
            access_.store->set_int("cd/read_offset_samples", static_cast<int>(read_offset_spin_.GetData()));
        }
    };
    read_offset_spin_.WhenEnter = [this]() {
        if (access_.store) {
            access_.store->set_int("cd/read_offset_samples", static_cast<int>(read_offset_spin_.GetData()));
            access_.store->save();
        }
    };
    card_.Add(offset_lbl_);
    card_.Add(read_offset_spin_);

    card_.Add(format_notice_);

    refresh_btn_.SetLabel("Refresh drives");
    refresh_btn_.WhenAction = [this]() { refresh_drives(); };
    scan_btn_.SetLabel("Load / scan audio CD");
    scan_btn_.WhenAction = [this]() { scan(); };
    lookup_btn_.SetLabel("Look up disc online");
    lookup_btn_.WhenAction = [this]() { lookup_metadata(); };
    eject_btn_.SetLabel("Eject");
    eject_btn_.WhenAction = [this]() { eject(); };
    rip_btn_.SetLabel("Rip selected tracks to WAV");
    rip_btn_.WhenAction = [this]() { rip(); };
    manual_search_toggle_.SetLabel("Manual online search...");
    manual_search_toggle_.WhenAction = [this]() {
        const bool show = manual_search_toggle_.Get() != 0;
        manual_search_.Show(show);
        if (show) manual_search_.seed_default_query_if_empty();
        Layout();
    };
    card_.Add(refresh_btn_);
    card_.Add(scan_btn_);
    card_.Add(lookup_btn_);
    card_.Add(eject_btn_);
    card_.Add(rip_btn_);
    card_.Add(manual_search_toggle_);

    manual_search_.Hide();
    card_.Add(manual_search_);

    artist_lbl_.SetLabel("Artist");
    artist_entry_.NullText("Artist (editable)");
    album_lbl_.SetLabel("Album");
    album_entry_.NullText("Album (editable)");
    year_lbl_.SetLabel("Year");
    year_entry_.NullText("Year");

    artist_entry_.WhenAction = [this]() {
        if (updating_metadata_ui_) return;
        artist_user_dirty_ = true;
        MetadataHydrator::upgrade_field(hydrated_.artist, to_std(artist_entry_.GetData()), MetaProvenance::UserEdited);
        hydrator_.mark_user_edited(hydrated_, false, true, false, false, false);
        if (toc_) apply_inline_manual_edits();
    };
    album_entry_.WhenAction = [this]() {
        if (updating_metadata_ui_) return;
        album_user_dirty_ = true;
        MetadataHydrator::upgrade_field(hydrated_.album, to_std(album_entry_.GetData()), MetaProvenance::UserEdited);
        hydrator_.mark_user_edited(hydrated_, false, false, true, false, false);
        if (toc_) apply_inline_manual_edits();
    };
    year_entry_.WhenAction = [this]() {
        if (updating_metadata_ui_) return;
        year_user_dirty_ = true;
        MetadataHydrator::upgrade_field(hydrated_.year, to_std(year_entry_.GetData()), MetaProvenance::UserEdited);
        hydrator_.mark_user_edited(hydrated_, false, false, false, true, false);
        if (toc_) apply_inline_manual_edits();
    };

    card_.Add(artist_lbl_);
    card_.Add(artist_entry_);
    card_.Add(album_lbl_);
    card_.Add(album_entry_);
    card_.Add(year_lbl_);
    card_.Add(year_entry_);

    disc_metadata_.SetText("No online disc metadata loaded.");
    card_.Add(disc_metadata_);

    table_.AddColumn("Rip", 46).Ctrls<Upp::Option>();
    table_.AddColumn("Track", 56);
    table_.AddColumn("Duration", 76);
    table_.AddColumn("Track title", 360).Edit(track_title_inline_edit_);
    table_.ColumnWidths("46 56 76 360");
    table_.WhenAcceptEdit = [this]() {
        if (!updating_metadata_ui_ && toc_) {
            const int r = table_.GetCursor();
            if (r >= 0) {
                if (static_cast<size_t>(r) >= track_title_user_dirty_.size()) {
                    track_title_user_dirty_.resize(std::max<size_t>(toc_->tracks.size(), static_cast<size_t>(r + 1)), false);
                }
                track_title_user_dirty_[static_cast<size_t>(r)] = true;
            }
            apply_inline_manual_edits();
        }
    };
    card_.Add(table_);

    cancel_btn_.SetLabel("Cancel operation");
    cancel_btn_.Disable();
    cancel_btn_.WhenAction = [this]() { if (player_) player_->cancel_jobs(); };
    card_.Add(cancel_btn_);

    update_format_ui();
}

/* Note: declare track_title_inline_edit_ as static thread-local or member — wait, let's check UppDiscPage header! */

void UppDiscPage::apply_theme(const UppAeroPalette &pal) {
    card_.set_palette(pal);
    title_lbl_.SetInk(pal.text_primary);
    notice_lbl_.SetInk(pal.text_muted);
    drive_lbl_.SetInk(pal.text_primary);
    read_mode_lbl_.SetInk(pal.text_primary);
    output_format_lbl_.SetInk(pal.text_primary);
    profile_lbl_.SetInk(pal.text_primary);
    output_lbl_.SetInk(pal.text_primary);
    offset_lbl_.SetInk(pal.text_primary);
    format_notice_.SetInk(pal.text_muted);
    artist_lbl_.SetInk(pal.text_primary);
    album_lbl_.SetInk(pal.text_primary);
    year_lbl_.SetInk(pal.text_primary);
    disc_metadata_.SetInk(pal.text_primary);
    manual_search_toggle_.SetColor(pal.text_primary);
    browse_output_btn_.SetImage(render_svg_icon_transparent(assets::kSvgFolder_cstr(), 13, pal.text_primary));
    refresh_btn_.SetImage(render_svg_icon_transparent(assets::kSvgRefresh_cstr(), 14, pal.text_primary));
    scan_btn_.SetImage(render_svg_icon_transparent(assets::kSvgCdRipper_cstr(), 14, pal.text_primary));
    lookup_btn_.SetImage(render_svg_icon_transparent(assets::kSvgGlobe_cstr(), 14, pal.text_primary));
    eject_btn_.SetImage(render_svg_icon_transparent(assets::kSvgEject_cstr(), 14, pal.text_primary));
    rip_btn_.SetImage(render_svg_icon_transparent(assets::kSvgSave_cstr(), 14, pal.accent));
    cancel_btn_.SetImage(render_svg_icon_transparent(assets::kSvgClose_cstr(), 13, pal.text_primary));
    manual_search_.apply_theme(pal);
}

void UppDiscPage::Layout() {
    const Upp::Size sz = GetSize();
    const int margin = 14;
    const int cw = std::max(320, sz.cx - 2 * margin);
    const int ch = std::max(320, sz.cy - 2 * margin);
    card_.SetRect(margin, margin, cw, ch);

    const int pad = 16;
    const int w = std::max(260, cw - 2 * pad);
    const int lbl_w = 190;
    const int fld_x = pad + lbl_w + 8;
    const int fld_w = std::max(100, w - lbl_w - 8);
    int y = 12;

    title_lbl_.SetRect(pad, y, w, 24);
    y += 28;
    notice_lbl_.SetRect(pad, y, w, 46);
    y += 52;

    drive_lbl_.SetRect(pad, y, lbl_w, 24);
    drives_.SetRect(fld_x, y, fld_w, 24);
    y += 28;

    read_mode_lbl_.SetRect(pad, y, lbl_w, 24);
    read_mode_.SetRect(fld_x, y, fld_w, 24);
    y += 28;

    output_format_lbl_.SetRect(pad, y, lbl_w, 24);
    output_format_.SetRect(fld_x, y, fld_w, 24);
    y += 28;

    profile_lbl_.SetRect(pad, y, lbl_w, 24);
    profile_.SetRect(fld_x, y, fld_w, 24);
    y += 28;

    output_lbl_.SetRect(pad, y, lbl_w, 24);
    const int browse_w = 88;
    output_edit_.SetRect(fld_x, y, std::max(80, fld_w - browse_w - 6), 24);
    browse_output_btn_.SetRect(fld_x + std::max(80, fld_w - browse_w - 6) + 6, y, browse_w, 24);
    y += 28;

    offset_lbl_.SetRect(pad, y, lbl_w, 24);
    read_offset_spin_.SetRect(fld_x, y, std::min(160, fld_w), 24);
    y += 28;

    format_notice_.SetRect(pad, y, w, 34);
    y += 38;

    const int col_w = std::max(90, (w - 16) / 3);
    refresh_btn_.SetRect(pad, y, col_w, 26);
    scan_btn_.SetRect(pad + col_w + 8, y, col_w, 26);
    lookup_btn_.SetRect(pad + 2 * (col_w + 8), y, w - 2 * (col_w + 8), 26);
    y += 30;

    eject_btn_.SetRect(pad, y, col_w, 26);
    rip_btn_.SetRect(pad + col_w + 8, y, col_w, 26);
    manual_search_toggle_.SetRect(pad + 2 * (col_w + 8), y, w - 2 * (col_w + 8), 26);
    y += 32;

    if (manual_search_.IsShown()) {
        manual_search_.SetRect(pad, y, w, 294);
        y += 300;
    }

    const int year_w = 72;
    const int rem_meta = std::max(140, w - 42 - 42 - 36 - year_w - 20);
    const int half_meta = rem_meta / 2;
    int mx = pad;
    artist_lbl_.SetRect(mx, y, 42, 24); mx += 44;
    artist_entry_.SetRect(mx, y, half_meta, 24); mx += half_meta + 8;
    album_lbl_.SetRect(mx, y, 42, 24); mx += 44;
    album_entry_.SetRect(mx, y, rem_meta - half_meta, 24); mx += (rem_meta - half_meta) + 8;
    year_lbl_.SetRect(mx, y, 36, 24); mx += 38;
    year_entry_.SetRect(mx, y, year_w, 24);
    y += 28;

    disc_metadata_.SetRect(pad, y, w, 20);
    y += 24;

    const int cancel_h = 26;
    const int table_h = std::max(76, ch - y - cancel_h - 18);
    table_.SetRect(pad, y, w, table_h);
    y += table_h + 6;
    cancel_btn_.SetRect(pad, y, w, cancel_h);
}

std::string UppDiscPage::selected_drive() const {
    const int idx = drives_.GetIndex();
    if (idx < 0 || static_cast<size_t>(idx) >= drive_list_.size()) return {};
    return trim_ascii(drive_list_[static_cast<size_t>(idx)]);
}

std::string UppDiscPage::selected_read_mode() const {
    const int idx = read_mode_.GetIndex();
    return idx >= 0 ? to_std(read_mode_.GetKey(idx)) : "secure";
}

std::string UppDiscPage::selected_output_format() const {
    const int idx = output_format_.GetIndex();
    return idx >= 0 ? to_std(output_format_.GetKey(idx)) : "wav";
}

std::string UppDiscPage::selected_encoder_backend() const {
    if (access_.selected_encoder_backend) {
        return normalize_encoder_backend_id(access_.selected_encoder_backend());
    }
    if (access_.store) {
        return normalize_encoder_backend_id(access_.store->get_string("conversion/encoder_backend", ZLAF_BACKEND_V6_STANDARD));
    }
    return ZLAF_BACKEND_V6_STANDARD;
}

bool UppDiscPage::profile_should_be_enabled(bool busy) const {
    if (busy || selected_output_format() != "7zlaf") return false;
    return get_encoder_backend_spec(selected_encoder_backend()).supports_profile_selection;
}

void UppDiscPage::update_format_ui() {
    const bool is_7z = (selected_output_format() == "7zlaf");
    const bool is_fast = (selected_read_mode() == "fast");
    const bool busy = player_ && player_->has_job("Task");
    const bool prof_en = profile_should_be_enabled(busy);
    profile_.Enable(prof_en);
    profile_lbl_.Enable(prof_en);
    output_lbl_.SetLabel(is_7z ? "Save .7ZLAF tracks to" : "Save WAV tracks to");
    rip_btn_.SetLabel(is_7z ? "Rip selected tracks to .7ZLAF" : "Rip selected tracks to WAV");

    const std::string read_clause = is_fast
        ? " Read mode: Fast / Burst performs a single pass with no redundant sector re-reads (CD read is not verified unless CTDB matches); short or failed reads still abort without concealment."
        : "";
    if (is_7z) {
        const auto spec = get_encoder_backend_spec(selected_encoder_backend());
        const std::string eff = resolve_effective_encoder_profile(spec.id, to_std(profile_.GetValue()));
        const std::string gen = encoder_generation_ui_label(spec.id);
        const std::string container = encoder_container_ui_label(spec.id);
        format_notice_.SetLabel(to_upp(
            "Output: verified lossless " + container + " with " + gen + " encoder provenance (" +
            eff + " profile, " + spec.short_label + " backend from Settings > Conversion). "
            "Exact PCM SHA-256, resolved track metadata, and optional artwork are verified before publishing; existing files are never overwritten." + read_clause
        ));
    } else {
        format_notice_.SetLabel(to_upp(
            "Output: uncompressed 16-bit/44.1 kHz WAV with resolved ID3v2 track metadata and optional artwork. Existing files are never overwritten." + read_clause
        ));
    }
}

void UppDiscPage::update_buttons() {
    if (!player_) return;
    const bool busy = player_->has_job("Task");
    refresh_btn_.Enable(!busy);
    scan_btn_.Enable(!busy);
    lookup_btn_.Enable(!busy);
    eject_btn_.Enable(!busy);
    rip_btn_.Enable(!busy);
    drives_.Enable(!busy);
    read_mode_.Enable(!busy);
    output_format_.Enable(!busy);
    read_offset_spin_.Enable(!busy);
    const bool prof_en = profile_should_be_enabled(busy);
    profile_.Enable(prof_en);
    profile_lbl_.Enable(prof_en);
    artist_entry_.Enable(!busy);
    album_entry_.Enable(!busy);
    year_entry_.Enable(!busy);
    manual_search_toggle_.Enable(!busy);
    cancel_btn_.Enable(busy || player_->has_job("ManualArtPreview"));
    manual_search_.update_buttons();
}

void UppDiscPage::select_drive(std::string_view device) {
    const std::string t = trim_ascii(device);
    if (t.empty() || selected_drive() == t) return;
    for (size_t i = 0; i < drive_list_.size(); ++i) {
        if (drive_list_[i] == t) {
            drives_.SetIndex(static_cast<int>(i));
            detected_signature_.clear();
            monitor_error_.clear();
            clear_disc();
            break;
        }
    }
}

void UppDiscPage::on_auto_detect_toggled(bool enabled) {
    if (enabled) {
        if (toc_) sync_queue_for_current_disc(false);
        else {
            detected_signature_.clear();
            poll_disc();
        }
    }
}

void UppDiscPage::on_auto_metadata_toggled(bool enabled) {
    if (!player_) return;
    if (!enabled) {
        player_->cancel_job("AutoCdLookup");
        return;
    }
    if (toc_ && !disc_meta_result_ && metadata_source_ != "manual") {
        start_auto_lookup_for_toc(*toc_, metadata_generation_);
    }
}

void UppDiscPage::clear_disc(std::string_view device) {
    const std::string target = !device.empty() ? std::string(device) : (toc_ ? toc_->device : std::string{});
    ++disc_epoch_;
    ++metadata_generation_;
    const uint64_t gen = hydrator_.begin_session();
    hydrated_ = HydratedTrackMeta{};
    hydrated_.generation_id = gen;
    metadata_source_ = "none";
    toc_.reset();
    disc_meta_result_.reset();
    disc_artwork_.clear();
    last_toc_signature_.clear();
    artist_user_dirty_ = false;
    album_user_dirty_ = false;
    year_user_dirty_ = false;
    track_title_user_dirty_.clear();

    updating_metadata_ui_ = true;
    artist_entry_.Clear();
    album_entry_.Clear();
    year_entry_.Clear();
    table_.Clear();
    updating_metadata_ui_ = false;

    disc_metadata_.SetText("No online disc metadata loaded.");
    manual_search_.clear_results("No disc loaded; scan an audio CD before searching.");
    if (!target.empty() && remove_cd_queue_) {
        remove_cd_queue_(target);
    }
    if (on_disc_state_changed_) on_disc_state_changed_();
}

void UppDiscPage::sync_queue_for_current_disc(bool only_if_present) {
    if (!toc_ || !sync_cd_queue_) return;
    sync_cd_queue_(*toc_, disc_meta_result_ ? &(*disc_meta_result_) : nullptr, disc_artwork_, only_if_present);
}

void UppDiscPage::apply_inline_manual_edits() {
    if (!toc_) return;
    ++metadata_generation_;
    metadata_source_ = "manual";
    detected_signature_ = toc_->signature();

    OnlineMetadataCandidate edited;
    edited.source = (disc_meta_result_ && !disc_meta_result_->source.empty())
                        ? disc_meta_result_->source
                        : "Manual edit";
    edited.artist = trim_ascii(to_std(artist_entry_.GetData()));
    edited.album = trim_ascii(to_std(album_entry_.GetData()));
    edited.year = trim_ascii(to_std(year_entry_.GetData()));
    edited.art_bytes = disc_artwork_;

    bool any_title = false;
    for (size_t row = 0; row < toc_->tracks.size(); ++row) {
        CdTrackEntry tr = toc_->tracks[row];
        if (static_cast<int>(row) < table_.GetCount()) {
            tr.title = trim_ascii(to_std(table_.Get(static_cast<int>(row), 3)));
            if (!tr.title.empty()) any_title = true;
        }
        edited.tracks.push_back(std::move(tr));
    }

    disc_meta_result_ = edited;
    std::string summary;
    for (const auto *f : {&edited.artist, &edited.album, &edited.year}) {
        if (!f->empty()) {
            if (!summary.empty()) summary += " - ";
            summary += *f;
        }
    }
    if (!summary.empty() || any_title) {
        set_plain_label(disc_metadata_, !summary.empty() ? summary : "Manual track metadata edited");
    } else {
        disc_metadata_.SetText("Manual metadata cleared.");
    }
    sync_queue_for_current_disc(true);
    if (on_disc_state_changed_) on_disc_state_changed_();
}

void UppDiscPage::apply_manual_metadata(const OnlineMetadataCandidate &cand, const std::vector<uint8_t> &artwork) {
    if (!toc_) return;
    ++metadata_generation_;
    metadata_source_ = "manual";
    detected_signature_ = toc_->signature();

    OnlineMetadataCandidate applied = cand;
    applied.art_bytes = artwork;
    if (applied.tracks.size() != toc_->tracks.size()) {
        applied.tracks.clear();
    }
    disc_meta_result_ = applied;
    disc_artwork_ = artwork;

    const uint64_t gen = hydrator_.begin_session();
    hydrated_ = HydratedTrackMeta{};
    hydrated_.generation_id = gen;
    hydrator_.merge_online(hydrated_, applied, artwork, gen);
    hydrator_.mark_user_edited(
        hydrated_,
        !applied.tracks.empty(),
        !applied.artist.empty(),
        !applied.album.empty(),
        !applied.year.empty(),
        !artwork.empty()
    );
    applied.artist = hydrated_.artist.value;
    applied.album = hydrated_.album.value;
    applied.year = hydrated_.year.value;
    if (!hydrated_.art.bytes.empty()) {
        disc_artwork_ = hydrated_.art.bytes;
        applied.art_bytes = disc_artwork_;
    }
    disc_meta_result_ = applied;

    std::string summary;
    for (const auto *f : {&applied.artist, &applied.album, &applied.year}) {
        if (!f->empty()) {
            if (!summary.empty()) summary += " - ";
            summary += *f;
        }
    }
    set_plain_label(disc_metadata_, !summary.empty() ? summary : "Manual metadata applied");

    updating_metadata_ui_ = true;
    artist_entry_.SetData(to_upp(applied.artist));
    album_entry_.SetData(to_upp(applied.album));
    year_entry_.SetData(to_upp(applied.year));
    artist_user_dirty_ = !applied.artist.empty();
    album_user_dirty_ = !applied.album.empty();
    year_user_dirty_ = !applied.year.empty();
    track_title_user_dirty_.assign(static_cast<size_t>(table_.GetCount()), !applied.tracks.empty());
    for (int row = 0; row < table_.GetCount(); ++row) {
        const std::string t = (static_cast<size_t>(row) < applied.tracks.size())
                                  ? applied.tracks[static_cast<size_t>(row)].title
                                  : std::string{};
        table_.Set(row, 3, to_upp_display(t));
    }
    updating_metadata_ui_ = false;

    sync_queue_for_current_disc(true);
    if (on_disc_state_changed_) on_disc_state_changed_();
}

void UppDiscPage::refresh_drives() {
    if (!player_) return;
    auto holder = std::make_shared<std::vector<std::string>>();
    player_->run_job(
        "Task",
        [holder](CancellationToken &, const auto &progress, std::string &) {
            char drives[32][64]{};
            size_t cnt = 0;
            if (zlaf_cd_list_drives(drives, 32, &cnt) == ZLAF_OK) {
                for (size_t i = 0; i < cnt; ++i) holder->emplace_back(drives[i]);
            }
            progress("Found " + std::to_string(holder->size()) + " optical drives.");
        },
        [this, holder]() {
            if (drive_list_ == *holder) return;
            const std::string prev = selected_drive();
            std::vector<std::pair<std::string, std::string>> items;
            items.reserve(holder->size());
            std::string desired = (!holder->empty() ? holder->front() : std::string{});
            for (const auto &d : *holder) {
                items.emplace_back(d, d);
                if (d == prev) desired = prev;
            }
            if (!sync_droplist_if_changed(drives_, items, desired, true)) return;
            drive_list_ = *holder;
            detected_signature_.clear();
            last_toc_signature_.clear();
            clear_disc();
        }
    );
}

void UppDiscPage::disc_loaded(const CdDiscToc &toc, bool auto_queue) {
    ++metadata_generation_;
    metadata_source_ = "none";
    toc_ = toc;
    last_toc_signature_ = toc.signature();
    disc_artwork_.clear();
    disc_meta_result_.reset();
    const uint64_t gen = hydrator_.begin_session();
    hydrated_ = HydratedTrackMeta{};
    hydrated_.generation_id = gen;
    manual_search_.clear_results("New disc scanned; run Search online to choose a release.");
    artist_user_dirty_ = false;
    album_user_dirty_ = false;
    year_user_dirty_ = false;
    track_title_user_dirty_.assign(toc.tracks.size(), false);

    updating_metadata_ui_ = true;
    artist_entry_.Clear();
    album_entry_.Clear();
    year_entry_.Clear();
    table_.Clear();
    for (size_t row = 0; row < toc.tracks.size(); ++row) {
        const auto &tr = toc.tracks[row];
        const int secs = static_cast<int>(tr.duration_sec);
        char dbuf[32]{};
        std::snprintf(dbuf, sizeof(dbuf), "%d:%02d", secs / 60, secs % 60);
        table_.Add(true, tr.track_number, to_upp(dbuf), Upp::String());
    }
    updating_metadata_ui_ = false;

    disc_metadata_.SetText("No online disc metadata loaded.");
    if (auto_queue) sync_queue_for_current_disc(false);
    if (on_disc_state_changed_) on_disc_state_changed_();
}

void UppDiscPage::scan() {
    if (!player_) return;
    const std::string dev = selected_drive();
    if (dev.empty()) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "Refresh and select an optical drive first.";
        });
        return;
    }
    if (player_->uses_cd_device(dev)) {
        player_->run_job("Task", [dev](CancellationToken &, const auto &, std::string &err) {
            err = "Stop direct CD playback on " + dev + " before rescanning the disc.";
        });
        return;
    }
    player_->cancel_job("AutoCdLookup");
    player_->cancel_job("DiscMonitor");
    clear_disc(dev);
    const int expected_epoch = disc_epoch_;
    auto toc_holder = std::make_shared<CdDiscToc>();

    player_->run_job(
        "Task",
        [dev, toc_holder](CancellationToken &cancel, const auto &progress, std::string &err_out) {
            load_audio_disc_blocking(dev, cancel, progress, *toc_holder, err_out);
        },
        [this, expected_epoch, dev, toc_holder]() {
            if (disc_epoch_ != expected_epoch || selected_drive() != dev) return;
            detected_signature_ = toc_holder->signature();
            const bool auto_q = !access_.get_toggle || access_.get_toggle("cd_auto_load_var");
            disc_loaded(*toc_holder, auto_q);
            if (!access_.cd_auto_online_metadata || access_.cd_auto_online_metadata()) {
                start_auto_lookup_for_toc(*toc_holder, metadata_generation_);
            }
        }
    );
}

void UppDiscPage::load_or_play_from_player(bool play_immediately) {
    if (!player_) return;
    const std::string dev = selected_drive();
    if (dev.empty()) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "Refresh and select an optical drive first.";
        });
        return;
    }
    if (toc_ && normalize_optical_device_id(toc_->device) == normalize_optical_device_id(dev)) {
        if (play_immediately) {
            if (play_cd_tracks_) {
                play_cd_tracks_(*toc_, disc_meta_result_ ? &(*disc_meta_result_) : nullptr, disc_artwork_);
            }
        } else {
            sync_queue_for_current_disc(false);
        }
        if (on_disc_state_changed_) on_disc_state_changed_();
        return;
    }

    if (play_immediately && player_->uses_cd_device(dev)) {
        player_->release_cd_device(dev);
    }
    player_->cancel_job("AutoCdLookup");
    player_->cancel_job("DiscMonitor");
    const int expected_epoch = ++disc_epoch_;
    auto toc_holder = std::make_shared<CdDiscToc>();

    player_->run_job(
        "Task",
        [dev, toc_holder](CancellationToken &cancel, const auto &progress, std::string &err_out) {
            load_audio_disc_blocking(dev, cancel, progress, *toc_holder, err_out);
        },
        [this, expected_epoch, dev, play_immediately, toc_holder]() {
            if (disc_epoch_ != expected_epoch || selected_drive() != dev) return;
            detected_signature_ = toc_holder->signature();
            clear_disc(dev);
            disc_loaded(*toc_holder, !play_immediately);
            if (play_immediately && play_cd_tracks_) {
                play_cd_tracks_(*toc_holder, nullptr, {});
            }
            if (!access_.cd_auto_online_metadata || access_.cd_auto_online_metadata()) {
                start_auto_lookup_for_toc(*toc_holder, metadata_generation_);
            }
        }
    );
}

void UppDiscPage::start_auto_lookup_for_toc(const CdDiscToc &toc, int expected_gen) {
    if (!player_ || player_->has_job("AutoCdLookup") || player_->is_closing()) return;
    const std::string expected_sig = toc.signature();
    const int expected_epoch = disc_epoch_;
    auto holder = std::make_shared<OnlineMetadataCandidate>();

    player_->run_job(
        "AutoCdLookup",
        [toc, holder](CancellationToken &cancel, const auto &progress, std::string &) {
            *holder = lookup_cd_disc_online(toc, cancel, progress);
        },
        [this, expected_epoch, expected_sig, expected_gen, holder]() {
            if (disc_epoch_ != expected_epoch || !toc_ || toc_->signature() != expected_sig) return;
            if (access_.cd_auto_online_metadata && !access_.cd_auto_online_metadata()) return;
            if (metadata_source_ == "manual" || metadata_generation_ != expected_gen) return;
            if (holder->album.empty() && holder->artist.empty()) return;
            display_metadata(*toc_, *holder, "auto");
        }
    );
}

void UppDiscPage::lookup_metadata() {
    if (!player_) return;
    if (!toc_) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "Scan an audio CD before looking up its metadata.";
        });
        return;
    }
    const CdDiscToc snap = *toc_;
    const int expected_epoch = disc_epoch_;
    auto holder = std::make_shared<OnlineMetadataCandidate>();

    player_->run_job(
        "Task",
        [snap, holder](CancellationToken &cancel, const auto &progress, std::string &err_out) {
            *holder = lookup_cd_disc_online(snap, cancel, progress);
            if (!cancel.is_cancelled() && holder->album.empty() && holder->artist.empty()) {
                err_out = "No CD metadata was returned by the online providers.";
            }
        },
        [this, expected_epoch, snap, holder]() {
            if (disc_epoch_ != expected_epoch || !toc_ || toc_->signature() != snap.signature()) return;
            display_metadata(*toc_, *holder, "lookup");
        }
    );
}

void UppDiscPage::display_metadata(
    const CdDiscToc &toc,
    const OnlineMetadataCandidate &res,
    std::string_view source_kind
) {
    if (!toc_ || toc_->signature() != toc.signature()) return;
    if (source_kind == "auto" && metadata_source_ == "manual") return;

    OnlineMetadataCandidate applied = res;
    const uint64_t gen = hydrator_.current_generation();
    if (hydrated_.generation_id != gen) {
        hydrated_ = HydratedTrackMeta{};
        hydrated_.generation_id = gen;
    }
    hydrator_.merge_online(hydrated_, res, res.art_bytes, gen);
    applied.artist = hydrated_.artist.value;
    applied.album = hydrated_.album.value;
    applied.year = hydrated_.year.value;
    if (!hydrated_.art.bytes.empty()) {
        applied.art_bytes = hydrated_.art.bytes;
    }

    std::string summary;
    for (const auto *f : {&applied.artist, &applied.album, &applied.year}) {
        if (!f->empty()) {
            if (!summary.empty()) summary += " - ";
            summary += *f;
        }
    }
    set_plain_label(disc_metadata_, !summary.empty() ? summary : "No album information returned");

    if (!res.tracks.empty() && res.tracks.size() != toc.tracks.size()) {
        return;
    }

    disc_artwork_ = applied.art_bytes;
    disc_meta_result_ = applied;
    metadata_source_ = std::string(source_kind);

    updating_metadata_ui_ = true;
    if (!artist_user_dirty_ && !artist_entry_.HasFocus()) artist_entry_.SetData(to_upp(applied.artist));
    if (!album_user_dirty_ && !album_entry_.HasFocus()) album_entry_.SetData(to_upp(applied.album));
    if (!year_user_dirty_ && !year_entry_.HasFocus()) year_entry_.SetData(to_upp(applied.year));
    if (!table_.IsEdit()) {
        for (size_t row = 0; row < toc.tracks.size() && static_cast<int>(row) < table_.GetCount(); ++row) {
            const bool row_dirty = row < track_title_user_dirty_.size() && track_title_user_dirty_[row];
            if (row_dirty) {
                if (disc_meta_result_ && row < disc_meta_result_->tracks.size()) {
                    disc_meta_result_->tracks[row].title = trim_ascii(to_std(table_.Get(static_cast<int>(row), 3)));
                }
                continue;
            }
            const std::string ttl = (row < res.tracks.size()) ? res.tracks[row].title : std::string{};
            table_.Set(static_cast<int>(row), 3, to_upp_display(ttl));
        }
    }
    updating_metadata_ui_ = false;

    const bool auto_load = !access_.get_toggle || access_.get_toggle("cd_auto_load_var");
    sync_queue_for_current_disc(!(source_kind == "auto" && auto_load));
    if (on_disc_state_changed_) on_disc_state_changed_();
}

void UppDiscPage::poll_disc() {
    if (!player_ || player_->is_closing() || player_->has_any_jobs()) return;
    const std::string dev = selected_drive();
    if (!dev.empty() && (!optical_drive_owner(dev).empty() || player_->uses_cd_device(dev))) {
        return;
    }

    const int expected_epoch = disc_epoch_;
    const std::string prev_sig = detected_signature_;

    struct PollOutcome {
        std::string state;
        std::vector<std::string> drives;
        CdDiscToc toc;
        std::string error;
    };
    auto out = std::make_shared<PollOutcome>();

    player_->run_job(
        "DiscMonitor",
        [dev, prev_sig, out](CancellationToken &, const auto &, std::string &) {
            if (dev.empty()) {
                char drives[32][64]{};
                size_t cnt = 0;
                if (zlaf_cd_list_drives(drives, 32, &cnt) == ZLAF_OK) {
                    for (size_t i = 0; i < cnt; ++i) out->drives.emplace_back(drives[i]);
                }
                out->state = "drives";
                return;
            }
            if (!optical_drive_owner(dev).empty()) {
                out->state = "busy";
                return;
            }
            int32_t st = 0;
            char err[512]{};
            if (zlaf_cd_drive_status(dev.c_str(), &st, err, sizeof(err)) != ZLAF_OK) {
                out->state = "error";
                out->error = err;
                return;
            }
            if (st != ZLAF_CD_STATUS_DISC_READY) {
                out->state = (st == ZLAF_CD_STATUS_NO_MEDIA) ? "empty" : "pending";
                return;
            }
            zlaf_cd_toc_t raw{};
            if (zlaf_cd_read_toc(dev.c_str(), &raw, err, sizeof(err)) != ZLAF_OK || raw.audio_track_count <= 0) {
                out->state = "empty";
                return;
            }
            out->toc.device = dev;
            out->toc.audio_leadout_lba = raw.audio_leadout_lba;
            out->toc.raw_leadout_lba = raw.raw_leadout_lba;
            out->toc.musicbrainz_disc_id = raw.musicbrainz_disc_id;
            out->toc.cddb_disc_id = raw.cddb_disc_id;
            out->toc.ctdb_toc = raw.ctdb_toc;
            for (int i = 0; i < raw.track_count; ++i) {
                if (raw.tracks[i].is_data) continue;
                out->toc.tracks.push_back(CdTrackEntry{
                    raw.tracks[i].track_number,
                    raw.tracks[i].start_lba,
                    raw.tracks[i].sectors,
                    raw.tracks[i].duration_sec,
                    {}
                });
            }
            out->state = (out->toc.signature() == prev_sig) ? "unchanged" : "new";
        },
        [this, expected_epoch, dev, out]() {
            if (out->state == "busy" || disc_epoch_ != expected_epoch || selected_drive() != dev) return;
            if (out->state == "unchanged") {
                last_toc_signature_ = detected_signature_;
                return;
            }
            if (out->state == "drives") {
                if (out->drives.empty() || out->drives == drive_list_) return;
                std::vector<std::pair<std::string, std::string>> items;
                items.reserve(out->drives.size());
                for (const auto &d : out->drives) items.emplace_back(d, d);
                if (!sync_droplist_if_changed(drives_, items, out->drives.front(), true)) return;
                drive_list_ = out->drives;
                if (on_disc_state_changed_) on_disc_state_changed_();
                if (!player_->is_closing()) {
                    Upp::PostCallback([this]() { poll_disc(); });
                }
                return;
            }
            if (out->state == "error") {
                monitor_error_ = out->error;
                return;
            }
            monitor_error_.clear();
            if (out->state == "empty") {
                if (!detected_signature_.empty() || toc_) {
                    detected_signature_.clear();
                    clear_disc(dev);
                }
            } else if (out->state == "new") {
                detected_signature_ = out->toc.signature();
                last_toc_signature_ = detected_signature_;
                const bool auto_q = !access_.get_toggle || access_.get_toggle("cd_auto_load_var");
                disc_loaded(out->toc, auto_q);
                if (!access_.cd_auto_online_metadata || access_.cd_auto_online_metadata()) {
                    start_auto_lookup_for_toc(out->toc, metadata_generation_);
                }
            }
        }
    );
}

void UppDiscPage::eject() {
    if (!player_) return;
    const std::string dev = selected_drive();
    if (dev.empty()) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "Select an optical drive first.";
        });
        return;
    }
    player_->cancel_job("AutoCdLookup");
    player_->cancel_job("DiscMonitor");
    if (player_->uses_cd_device(dev)) player_->release_cd_device(dev);
    detected_signature_.clear();
    clear_disc(dev);

    player_->run_job(
        "Task",
        [dev](CancellationToken &, const auto &progress, std::string &err_out) {
            std::string busy;
            if (!try_claim_optical_drive(dev, "eject", &busy)) {
                err_out = "Optical drive " + dev + " is busy (" + busy + ").";
                return;
            }
            char err[512]{};
            const int rc = zlaf_cd_tray_control(dev.c_str(), 1, err, sizeof(err));
            release_optical_drive(dev, "eject");
            if (rc != ZLAF_OK) {
                err_out = err[0] ? std::string(err) : ("Could not eject optical drive " + dev + ".");
                return;
            }
            progress("Ejected " + dev + ": Tray opened");
        },
        [this, dev]() {
            detected_signature_.clear();
            clear_disc(dev);
        }
    );
}

void UppDiscPage::rip() {
    if (!player_) return;
    if (!toc_) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "Scan an audio CD first.";
        });
        return;
    }
    std::vector<std::pair<CdTrackEntry, std::string>> selected;
    for (size_t row = 0; row < toc_->tracks.size() && static_cast<int>(row) < table_.GetCount(); ++row) {
        const bool checked = static_cast<bool>(table_.Get(static_cast<int>(row), 0));
        if (checked) {
            selected.emplace_back(
                toc_->tracks[row],
                trim_ascii(to_std(table_.Get(static_cast<int>(row), 3)))
            );
        }
    }
    if (selected.empty()) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "Select at least one audio track.";
        });
        return;
    }
    const std::string output_root = trim_ascii(to_std(output_edit_.GetData()));
    if (output_root.empty()) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "Choose an output folder first.";
        });
        return;
    }
    if (player_->uses_cd_device(toc_->device)) {
        const std::string dev = toc_->device;
        player_->run_job("Task", [dev](CancellationToken &, const auto &, std::string &err) {
            err = "Stop direct CD playback on " + dev + " before starting a CD rip.";
        });
        return;
    }

    const CdDiscToc toc_snap = *toc_;
    const bool is_7z = (selected_output_format() == "7zlaf");
    const bool is_fast = (selected_read_mode() == "fast");
    const std::string backend_id = selected_encoder_backend();
    const std::string profile_name = resolve_effective_encoder_profile(backend_id, to_std(profile_.GetValue()));
    const int read_offset = static_cast<int>(read_offset_spin_.GetData());
    const bool want_c2 = access_.get_toggle && access_.get_toggle("cd_use_c2_var");
    const bool want_ctdb = access_.get_toggle && access_.get_toggle("cd_ctdb_var");
    const bool want_log = !access_.get_toggle || access_.get_toggle("cd_savelog_var");
    const bool want_eject = access_.get_toggle && access_.get_toggle("cd_eject_done_var");
    const bool want_autoload = !access_.get_toggle || access_.get_toggle("cd_autoload_var");
    const bool want_art = !access_.get_toggle || access_.get_toggle("cd_embed_art_var");
    const bool want_sidecar = access_.store && access_.store->get_bool("conversion/sidecar_cover_art", false);
    const std::vector<uint8_t> art_bytes = (want_art || want_sidecar) ? disc_artwork_ : std::vector<uint8_t>{};
    const std::string artist = trim_ascii(to_std(artist_entry_.GetData()));
    const std::string album = trim_ascii(to_std(album_entry_.GetData()));
    const std::string year = trim_ascii(to_std(year_entry_.GetData()));
    const std::string album_folder = cd_album_subfolder_name(album, toc_snap.musicbrainz_disc_id);
    const std::filesystem::path album_output_dir = u8_to_path(output_root) / u8_to_path(album_folder);

    if (access_.store) {
        access_.store->set_string("cd_ripper/output_root", output_root);
        access_.store->set_int("cd/read_offset_samples", read_offset);
        access_.store->save();
    }

    if (want_ctdb && selected.size() != toc_snap.tracks.size()) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "CTDB whole-disc verification requires all audio tracks on the disc to be selected; "
                  "select all tracks or disable 'CTDB whole-disc verify and Reed-Solomon repair' in Settings > CD ripper.";
        });
        return;
    }

    auto created_files = std::make_shared<std::vector<std::string>>();
    auto summary_out = std::make_shared<std::string>();
    auto ejected_out = std::make_shared<bool>(false);
    EncoderLogBuffer *enc_log_ptr = &player_->encoder_log();
    if (access_.set_taskbar_progress) access_.set_taskbar_progress(0, selected.size(), true);

    player_->run_job(
        "Task",
        [=](CancellationToken &cancel, const auto &progress, std::string &err_out) {
            std::string busy;
            if (!try_claim_optical_drive(toc_snap.device, "CD rip", &busy)) {
                err_out = "Optical drive " + toc_snap.device + " is busy (" + busy + ").";
                return;
            }
            bool drive_released = false;
            auto rel_guard = [&]() {
                if (!drive_released) {
                    release_optical_drive(toc_snap.device, "CD rip");
                    drive_released = true;
                }
            };

            std::error_code ec;
            if (!std::filesystem::exists(album_output_dir, ec) && !std::filesystem::create_directories(album_output_dir, ec)) {
                rel_guard();
                err_out = "Cannot create album output folder: " + path_to_native_u8(album_output_dir);
                return;
            }

            std::string sidecar_basename;
            if (want_sidecar && is_7z && !art_bytes.empty()) {
                std::string sc_err;
                sidecar_basename = write_sidecar_7zart(path_to_u8(album_output_dir), art_bytes, album, &sc_err);
                if (sidecar_basename.empty()) {
                    rel_guard();
                    err_out = sc_err.empty() ? "Failed to write cover.7zart sidecar" : sc_err;
                    return;
                }
            }

            std::set<std::string> planned_targets;
            for (const auto &[tr, ttl] : selected) {
                const auto dst = album_output_dir / u8_to_path(cd_rip_track_filename(tr.track_number, is_7z, ttl));
                const std::string dst_key = ascii_to_lower(path_to_u8(dst));
                if (!planned_targets.insert(dst_key).second) {
                    rel_guard();
                    err_out = "Track titles produce duplicate output filename: " + path_to_u8(dst.filename());
                    return;
                }
                if (std::filesystem::exists(dst, ec)) {
                    rel_guard();
                    err_out = "Output already exists (refusing to overwrite): " + path_to_native_u8(dst);
                    return;
                }
            }
            const auto log_dst = album_output_dir / "rip_log.txt";
            if (want_log && std::filesystem::exists(log_dst, ec)) {
                rel_guard();
                err_out = "rip_log.txt already exists in output folder: " + path_to_native_u8(log_dst);
                return;
            }

            if (want_c2) {
                zlaf_cd_c2_probe_t probe{};
                if (zlaf_cd_probe_c2(toc_snap.device.c_str(), selected.front().first.start_lba, &probe) != ZLAF_OK || !probe.supported) {
                    rel_guard();
                    err_out = std::string("CD C2 error pointers unavailable: ") +
                              (probe.detail[0] ? probe.detail : "drive rejected the probe") +
                              ". No silent fallback was used; disable 'C2 error pointers' in Settings > CD ripper.";
                    return;
                }
            }

            const auto stage_dir = album_output_dir / (".zlaf_cd_stage_" + local_compact_timestamp());
            std::filesystem::create_directories(stage_dir, ec);
            struct StageCleaner {
                std::filesystem::path dir;
                ~StageCleaner() { std::error_code lec; std::filesystem::remove_all(dir, lec); }
            } stage_cleaner{stage_dir};

            std::vector<std::string> log_lines;
            log_lines.push_back("7ZLAF Studio Native C++23 CD Rip Log \xE2\x80\x94 " + utc_iso_timestamp());
            log_lines.push_back(
                "Drive: " + toc_snap.device + " | DiscID: " + toc_snap.musicbrainz_disc_id +
                " | Mode: " + (is_fast ? "Fast/Burst" : "Secure") +
                " | C2: " + (want_c2 ? "Yes" : "No") +
                " | CTDB: " + (want_ctdb ? "Yes" : "No") +
                " | Offset: " + std::to_string(read_offset) + " samples"
            );

            auto publish_staged_track = [&](
                const CdTrackEntry &tr,
                const std::string &ttl,
                const std::filesystem::path &src_wav_path,
                const zlaf_cd_rip_result_t &rstats
            ) -> bool {
                char num_buf[16]{};
                std::snprintf(num_buf, sizeof(num_buf), "%02d", tr.track_number);
                const std::string final_title = ttl.empty() ? ("Track " + std::string(num_buf)) : ttl;
                const auto dst_path = album_output_dir / u8_to_path(cd_rip_track_filename(tr.track_number, is_7z, ttl));
                const std::string wav_u8 = path_to_u8(src_wav_path);
                const std::string dst_u8 = path_to_u8(dst_path);

                std::map<std::string, std::string> tmap;
                tmap["title"] = final_title;
                if (!artist.empty()) tmap["artist"] = artist;
                if (!album.empty()) tmap["album"] = album;
                if (!year.empty()) tmap["year"] = year;
                tmap["tracknumber"] = std::to_string(tr.track_number);

                if (is_7z) {
                    progress("Encoding & verifying .7ZLAF track " + std::to_string(tr.track_number) + "...");
                    const std::string tjson = build_tags_json_compact(tmap);
                    zlaf_encode_options_t eopts{};
                    eopts.backend = backend_id.c_str();
                    eopts.classic_profile = profile_name.c_str();
                    eopts.tags_json = tjson.c_str();
                    if (!art_bytes.empty()) {
                        eopts.artwork_data = art_bytes.data();
                        eopts.artwork_len = art_bytes.size();
                    }
                    if (want_sidecar && !sidecar_basename.empty()) {
                        eopts.art_file = sidecar_basename.c_str();
                    }
                    eopts.cancel_flag = &cancel.c_flag;
                    eopts.cd_track_number = tr.track_number;
                    eopts.event_cb = &EncoderLogBuffer::event_trampoline;
                    eopts.event_user_data = enc_log_ptr;
                    zlaf_encode_stats_t estats{};
                    const int erc = zlaf_encode_wav_to_v5_file(wav_u8.c_str(), dst_u8.c_str(), 0, &eopts, &estats);
                    std::filesystem::remove(src_wav_path, ec);
                    if (erc != ZLAF_OK) {
                        if (!cancel.is_cancelled()) {
                            err_out = ".7ZLAF encode failed on track " + std::to_string(tr.track_number) +
                                      " (" + zlaf_status_message(erc) + ").";
                        }
                        return false;
                    }
                } else {
                    zlaf_media_tags_t mt{};
                    std::strncpy(mt.title, final_title.c_str(), sizeof(mt.title) - 1);
                    std::strncpy(mt.artist, artist.c_str(), sizeof(mt.artist) - 1);
                    std::strncpy(mt.album, album.c_str(), sizeof(mt.album) - 1);
                    std::strncpy(mt.year, year.c_str(), sizeof(mt.year) - 1);
                    std::snprintf(mt.track_number, sizeof(mt.track_number), "%d", tr.track_number);
                    mt.artwork_data = art_bytes.empty() ? nullptr : const_cast<uint8_t *>(art_bytes.data());
                    mt.artwork_len = art_bytes.size();
                    const int tag_rc = zlaf_write_media_tags(wav_u8.c_str(), &mt, 1, art_bytes.empty() ? 0 : 1, 0);
                    if (tag_rc != ZLAF_OK) {
                        std::filesystem::remove(src_wav_path, ec);
                        err_out = "Failed writing WAV metadata/artwork on track " + std::to_string(tr.track_number) +
                                  " (" + zlaf_status_message(tag_rc) + ").";
                        return false;
                    }
                    std::filesystem::rename(src_wav_path, dst_path, ec);
                    if (ec) {
                        std::filesystem::remove(src_wav_path, ec);
                        err_out = "Could not publish WAV output: " + path_to_native_u8(dst_path);
                        return false;
                    }
                }

                created_files->push_back(dst_u8);
                char line_buf[512]{};
                std::snprintf(
                    line_buf, sizeof(line_buf),
                    "Track %02d: %s; sectors %d; CRC32 0x%08x; retries %d; C2 stitched %d",
                    tr.track_number,
                    path_to_u8(dst_path.filename()).c_str(),
                    static_cast<int>(rstats.sectors_ripped),
                    static_cast<unsigned>(rstats.crc32),
                    static_cast<int>(rstats.retries),
                    static_cast<int>(rstats.c2_stitched_sectors)
                );
                log_lines.emplace_back(line_buf);
                return true;
            };

            std::string ctdb_summary_clause;
            if (want_ctdb) {
                std::string ctdb_toc = trim_ascii(toc_snap.ctdb_toc);
                std::vector<int32_t> track_start_lbas;
                for (const auto &t : toc_snap.tracks) track_start_lbas.push_back(t.start_lba);
                if (ctdb_toc.empty()) {
                    for (const auto &t : toc_snap.tracks) {
                        if (!ctdb_toc.empty()) ctdb_toc.push_back(':');
                        ctdb_toc += std::to_string(t.start_lba);
                    }
                    ctdb_toc += ":" + std::to_string(toc_snap.audio_leadout_lba);
                }

                std::vector<std::filesystem::path> staged_wavs(selected.size());
                std::vector<std::filesystem::path> repaired_wavs(selected.size());
                std::vector<zlaf_cd_rip_result_t> rip_results(selected.size());
                bool any_unrecovered = false;

                for (size_t idx = 0; idx < selected.size(); ++idx) {
                    if (cancel.is_cancelled()) { rel_guard(); return; }
                    const auto &[tr, ttl] = selected[idx];
                    char nbuf[32]{};
                    std::snprintf(nbuf, sizeof(nbuf), "%02d", tr.track_number);
                    staged_wavs[idx] = stage_dir / ("stage_track_" + std::string(nbuf) + ".wav");
                    repaired_wavs[idx] = stage_dir / ("repaired_track_" + std::string(nbuf) + ".wav");
                    progress("Staging track " + std::to_string(idx + 1) + "/" + std::to_string(selected.size()) + " for CTDB...");

                    zlaf_cd_rip_options_t ropts{};
                    ropts.read_mode = is_fast ? ZLAF_CD_READ_FAST : ZLAF_CD_READ_SECURE;
                    ropts.use_c2 = want_c2 ? 1 : 0;
                    ropts.read_offset_samples = read_offset;
                    ropts.allow_concealment = 1;
                    ropts.output_format = ZLAF_CD_OUT_WAV;
                    ropts.overwrite = 1;
                    ropts.cancel_flag = &cancel.c_flag;

                    char rerr[512]{};
                    const std::string sw_u8 = path_to_u8(staged_wavs[idx]);
                    const int rc = zlaf_cd_rip_track(
                        toc_snap.device.c_str(), tr.start_lba, tr.start_lba + tr.sectors,
                        toc_snap.audio_leadout_lba, sw_u8.c_str(), &ropts, &rip_results[idx], rerr, sizeof(rerr)
                    );
                    if (rc != ZLAF_OK) {
                        rel_guard();
                        if (!cancel.is_cancelled()) {
                            err_out = rerr[0] ? std::string(rerr) : ("CD rip failed on track " + std::to_string(tr.track_number) + ".");
                        }
                        return;
                    }
                    if (rip_results[idx].concealed_sectors > 0 || rip_results[idx].c2_unresolved_sectors > 0) {
                        any_unrecovered = true;
                    }
                }

                std::vector<std::string> staged_u8(selected.size());
                std::vector<std::string> repaired_u8(selected.size());
                std::vector<const char *> staged_ptrs(selected.size());
                std::vector<const char *> repaired_ptrs(selected.size());
                for (size_t idx = 0; idx < selected.size(); ++idx) {
                    staged_u8[idx] = path_to_u8(staged_wavs[idx]);
                    repaired_u8[idx] = path_to_u8(repaired_wavs[idx]);
                    staged_ptrs[idx] = staged_u8[idx].c_str();
                    repaired_ptrs[idx] = repaired_u8[idx].c_str();
                }

                auto ctdb_prog = [](const char *msg, void *ud) {
                    auto *fn = static_cast<const std::function<void(const std::string &)> *>(ud);
                    if (fn && msg && msg[0]) (*fn)(msg);
                };
                progress("Querying CUETools Database (db.cue.tools) for whole-disc verification...");
                zlaf_ctdb_result_t ctdb_res{};
                const int ctdb_rc = zlaf_ctdb_verify_and_repair_disc(
                    ctdb_toc.c_str(), staged_ptrs.data(), repaired_ptrs.data(), selected.size(),
                    track_start_lbas.data(), nullptr, 0, read_offset, 1,
                    ctdb_prog, const_cast<void *>(static_cast<const void *>(&progress)),
                    &cancel.c_flag, &ctdb_res
                );
                if (cancel.is_cancelled() || ctdb_rc == ZLAF_ERR_CANCELLED) { rel_guard(); return; }

                const std::string ctdb_status = ctdb_res.status[0] ? trim_ascii(ctdb_res.status) : "CTDB unverified";
                const std::string ctdb_detail = trim_ascii(ctdb_res.detail);
                if (ctdb_rc != ZLAF_OK || !ctdb_res.verified || (any_unrecovered && !ctdb_res.repaired)) {
                    rel_guard();
                    err_out = "CTDB whole-disc verification failed: " + ctdb_status +
                              (ctdb_detail.empty() ? "" : (" (" + ctdb_detail + ")")) +
                              ". Staged files were removed and no unverified tracks were published.";
                    return;
                }
                const std::string ctdb_log_line = "CTDB: " + ctdb_status + " (offset " +
                                                  std::to_string(ctdb_res.detected_offset) + " samples)";
                log_lines.push_back(ctdb_log_line);
                ctdb_summary_clause = " [" + ctdb_log_line + "]";

                for (size_t idx = 0; idx < selected.size(); ++idx) {
                    if (cancel.is_cancelled()) { rel_guard(); return; }
                    const auto &pub = (ctdb_res.repaired && std::filesystem::exists(repaired_wavs[idx], ec))
                                          ? repaired_wavs[idx]
                                          : staged_wavs[idx];
                    if (!publish_staged_track(selected[idx].first, selected[idx].second, pub, rip_results[idx])) {
                        rel_guard();
                        return;
                    }
                }
            } else {
                for (size_t idx = 0; idx < selected.size(); ++idx) {
                    if (cancel.is_cancelled()) break;
                    const auto &[tr, ttl] = selected[idx];
                    char nbuf[32]{};
                    std::snprintf(nbuf, sizeof(nbuf), "%02d", tr.track_number);
                    const auto tmp_wav = stage_dir / ("stage_track_" + std::string(nbuf) + ".wav");
                    std::filesystem::remove(tmp_wav, ec);
                    progress("Ripping track " + std::to_string(idx + 1) + "/" + std::to_string(selected.size()) + "...");

                    zlaf_cd_rip_options_t ropts{};
                    ropts.read_mode = is_fast ? ZLAF_CD_READ_FAST : ZLAF_CD_READ_SECURE;
                    ropts.use_c2 = want_c2 ? 1 : 0;
                    ropts.read_offset_samples = read_offset;
                    ropts.allow_concealment = 0;
                    ropts.output_format = ZLAF_CD_OUT_WAV;
                    ropts.overwrite = 1;
                    ropts.cancel_flag = &cancel.c_flag;

                    zlaf_cd_rip_result_t rstats{};
                    char rerr[512]{};
                    const std::string wav_u8 = path_to_u8(tmp_wav);
                    const int rc = zlaf_cd_rip_track(
                        toc_snap.device.c_str(), tr.start_lba, tr.start_lba + tr.sectors,
                        toc_snap.audio_leadout_lba, wav_u8.c_str(), &ropts, &rstats, rerr, sizeof(rerr)
                    );
                    if (rc != ZLAF_OK) {
                        std::filesystem::remove(tmp_wav, ec);
                        rel_guard();
                        if (!cancel.is_cancelled()) {
                            err_out = rerr[0] ? std::string(rerr) : ("CD rip failed on track " + std::to_string(tr.track_number) + ".");
                        }
                        return;
                    }
                    if (!publish_staged_track(tr, ttl, tmp_wav, rstats)) {
                        rel_guard();
                        return;
                    }
                }
            }

            if (want_log && !cancel.is_cancelled() && !std::filesystem::exists(log_dst, ec)) {
                std::ofstream lf(log_dst, std::ios::binary | std::ios::trunc);
                for (const auto &l : log_lines) lf << l << "\n";
            }
            if (want_eject && !cancel.is_cancelled()) {
                char eerr[256]{};
                if (zlaf_cd_tray_control(toc_snap.device.c_str(), 1, eerr, sizeof(eerr)) == ZLAF_OK) {
                    *ejected_out = true;
                }
            }
            rel_guard();

            const auto spec = get_encoder_backend_spec(backend_id);
            *summary_out = (is_7z
                                ? ("Ripped " + std::to_string(created_files->size()) + " track(s) to .7ZLAF (" + profile_name + ", " + spec.short_label + ").")
                                : ("Ripped " + std::to_string(created_files->size()) + " track(s) to WAV.")) +
                           ctdb_summary_clause;
            progress(*summary_out);
        },
        [this, toc_snap, want_autoload, created_files, ejected_out]() {
            if (access_.set_taskbar_progress) access_.set_taskbar_progress(0, 0, false);
            if (want_autoload && add_files_to_queue_ && !created_files->empty()) {
                add_files_to_queue_(*created_files);
            }
            if (*ejected_out) {
                detected_signature_.clear();
                clear_disc(toc_snap.device);
            }
        }
    );
}

/* ================= UppConversionPage ================= */

UppConversionPage::UppConversionPage(
    PlayerController *player,
    bool batch,
    PageSettingsAccess access,
    std::function<void(const std::vector<std::string> &)> add_files_to_queue
) : player_(player),
    batch_(batch),
    access_(std::move(access)),
    add_files_to_queue_(std::move(add_files_to_queue)),
    manual_search_(
        player,
        batch ? "batch" : "single",
        [this](const OnlineMetadataCandidate &c, const std::vector<uint8_t> &art) { apply_manual_metadata(c, art); },
        [this]() {
            std::string q = trim_ascii(to_std(artist_edit_.GetData()));
            const std::string t = batch_ ? "" : trim_ascii(to_std(track_title_edit_.GetData()));
            const std::string alb = trim_ascii(to_std(album_edit_.GetData()));
            for (const auto *part : {&t, &alb}) {
                if (!part->empty()) {
                    if (!q.empty()) q.push_back(' ');
                    q += *part;
                }
            }
            if (q.empty()) {
                const std::string src = trim_ascii(to_std(source_edit_.GetData()));
                if (!src.empty()) q = path_to_u8(u8_to_path(src).stem());
            }
            return q;
        },
        {},
        [this]() {
            return !access_.get_toggle || access_.get_toggle(batch_ ? "batch_embed_art_var" : "embed_art_var");
        }
    ) {

    Add(card_);

    title_lbl_.SetLabel(batch_ ? "Batch album conversion" : "Single-track conversion");
    title_lbl_.SetFont(Upp::StdFont(16).Bold());
    card_.Add(title_lbl_);
    card_.Add(encoder_notice_);

    source_lbl_.SetLabel(batch_ ? "Source folder" : "Audio file");
    source_edit_.SetReadOnly();
    browse_source_btn_.SetLabel("Browse...");
    browse_source_btn_.WhenAction = [this]() { browse_source(); };
    card_.Add(source_lbl_);
    card_.Add(source_edit_);
    card_.Add(browse_source_btn_);

    output_lbl_.SetLabel(batch_ ? "Output folder" : "Output .7ZLAF file");
    browse_output_btn_.SetLabel("Browse...");
    browse_output_btn_.WhenAction = [this]() { browse_output(); };
    card_.Add(output_lbl_);
    card_.Add(output_edit_);
    card_.Add(browse_output_btn_);

    profile_lbl_.SetLabel("Compression profile");
    profile_.Add("Fast", "Fast");
    profile_.Add("Aggressive", "Aggressive");
    profile_.Add("Insane", "Insane");
    profile_.SetIndex(0);
    card_.Add(profile_lbl_);
    card_.Add(profile_);

    if (!batch_) {
        track_title_lbl_.SetLabel("Title override (optional)");
        track_title_edit_.WhenAction = [this]() {
            title_user_dirty_ = true;
            MetadataHydrator::upgrade_field(hydrated_.title, to_std(track_title_edit_.GetData()), MetaProvenance::UserEdited);
            hydrator_.mark_user_edited(hydrated_, true, false, false, false, false);
        };
        card_.Add(track_title_lbl_);
        card_.Add(track_title_edit_);
    }

    artist_lbl_.SetLabel(batch_ ? "Artist override" : "Artist override (optional)");
    artist_edit_.WhenAction = [this]() {
        artist_user_dirty_ = true;
        MetadataHydrator::upgrade_field(hydrated_.artist, to_std(artist_edit_.GetData()), MetaProvenance::UserEdited);
        hydrator_.mark_user_edited(hydrated_, false, true, false, false, false);
    };
    album_lbl_.SetLabel(batch_ ? "Album override" : "Album override (optional)");
    album_edit_.WhenAction = [this]() {
        album_user_dirty_ = true;
        MetadataHydrator::upgrade_field(hydrated_.album, to_std(album_edit_.GetData()), MetaProvenance::UserEdited);
        hydrator_.mark_user_edited(hydrated_, false, false, true, false, false);
    };
    year_lbl_.SetLabel(batch_ ? "Year override" : "Year override (optional)");
    year_edit_.WhenAction = [this]() {
        year_user_dirty_ = true;
        MetadataHydrator::upgrade_field(hydrated_.year, to_std(year_edit_.GetData()), MetaProvenance::UserEdited);
        hydrator_.mark_user_edited(hydrated_, false, false, false, true, false);
    };
    card_.Add(artist_lbl_);
    card_.Add(artist_edit_);
    card_.Add(album_lbl_);
    card_.Add(album_edit_);
    card_.Add(year_lbl_);
    card_.Add(year_edit_);

    artwork_lbl_.SetLabel("Album artwork (optional)");
    artwork_edit_.SetReadOnly();
    browse_artwork_btn_.SetLabel("Browse...");
    browse_artwork_btn_.WhenAction = [this]() { browse_artwork(); };
    card_.Add(artwork_lbl_);
    card_.Add(artwork_edit_);
    card_.Add(browse_artwork_btn_);

    if (batch_) {
        recursive_chk_.SetLabel("Include subfolders (existing outputs are skipped)");
        recursive_chk_.Set(1);
        card_.Add(recursive_chk_);
    }

    artwork_status_.SetText("No replacement artwork selected; embedded/source-folder artwork is preserved.");
    card_.Add(artwork_status_);

    lookup_btn_.SetLabel("Look up missing metadata and album art online");
    lookup_btn_.WhenAction = [this]() { lookup_missing_online(); };
    manual_search_toggle_.SetLabel("Manual online search...");
    manual_search_toggle_.WhenAction = [this]() {
        const bool show = manual_search_toggle_.Get() != 0;
        manual_search_.Show(show);
        if (show) manual_search_.seed_default_query_if_empty();
        Layout();
    };
    card_.Add(lookup_btn_);
    card_.Add(manual_search_toggle_);

    manual_search_.Hide();
    card_.Add(manual_search_);

    footer_note_.SetLabel(batch_
        ? "Existing tags and artwork are copied when enabled in Settings. Choose a replacement cover, use exact missing-tag lookup, "
          "or open Manual online search to preview multiple candidates and explicitly replace metadata/cover art."
        : "Existing tags and artwork are copied when enabled in Settings. Choose a replacement cover, use exact missing-tag lookup, "
          "or open Manual online search to preview multiple candidates and explicitly replace metadata/cover art."
    );
    card_.Add(footer_note_);

    start_btn_.SetLabel(batch_ ? "Start conversion" : "Encode to .7ZLAF");
    start_btn_.WhenAction = [this]() { start_encode(); };
    card_.Add(start_btn_);

    cancel_btn_.SetLabel("Cancel operation");
    cancel_btn_.Disable();
    cancel_btn_.WhenAction = [this]() { if (player_) player_->cancel_jobs(); };
    card_.Add(cancel_btn_);

    refresh_encoder_notice();
    update_buttons();
}

void UppConversionPage::apply_theme(const UppAeroPalette &pal) {
    card_.set_palette(pal);
    title_lbl_.SetInk(pal.text_primary);
    encoder_notice_.SetInk(pal.text_muted);
    source_lbl_.SetInk(pal.text_primary);
    output_lbl_.SetInk(pal.text_primary);
    profile_lbl_.SetInk(pal.text_primary);
    track_title_lbl_.SetInk(pal.text_primary);
    artist_lbl_.SetInk(pal.text_primary);
    album_lbl_.SetInk(pal.text_primary);
    year_lbl_.SetInk(pal.text_primary);
    artwork_lbl_.SetInk(pal.text_primary);
    artwork_status_.SetInk(pal.text_muted);
    footer_note_.SetInk(pal.text_muted);
    recursive_chk_.SetColor(pal.text_primary);
    manual_search_toggle_.SetColor(pal.text_primary);
    const Upp::Image fld_ico = render_svg_icon_transparent(assets::kSvgFolder_cstr(), 13, pal.text_primary);
    browse_source_btn_.SetImage(fld_ico);
    browse_output_btn_.SetImage(fld_ico);
    browse_artwork_btn_.SetImage(fld_ico);
    lookup_btn_.SetImage(render_svg_icon_transparent(assets::kSvgGlobe_cstr(), 14, pal.text_primary));
    start_btn_.SetImage(render_svg_icon_transparent(
        batch_ ? assets::kSvgBatchConverter_cstr() : assets::kSvgSingleTrack_cstr(), 14, pal.accent
    ));
    cancel_btn_.SetImage(render_svg_icon_transparent(assets::kSvgClose_cstr(), 13, pal.text_primary));
    manual_search_.apply_theme(pal);
}

void UppConversionPage::Layout() {
    const Upp::Size sz = GetSize();
    const int margin = 14;
    const int cw = std::max(320, sz.cx - 2 * margin);
    const int ch = std::max(320, sz.cy - 2 * margin);
    card_.SetRect(margin, margin, cw, ch);

    const int pad = 16;
    const int w = std::max(260, cw - 2 * pad);
    const int lbl_w = 185;
    const int fld_x = pad + lbl_w + 8;
    const int fld_w = std::max(100, w - lbl_w - 8);
    const int browse_w = 88;
    int y = 12;

    title_lbl_.SetRect(pad, y, w, 24);
    y += 28;
    encoder_notice_.SetRect(pad, y, w, 64);
    y += 70;

    source_lbl_.SetRect(pad, y, lbl_w, 24);
    source_edit_.SetRect(fld_x, y, std::max(80, fld_w - browse_w - 6), 24);
    browse_source_btn_.SetRect(fld_x + std::max(80, fld_w - browse_w - 6) + 6, y, browse_w, 24);
    y += 28;

    output_lbl_.SetRect(pad, y, lbl_w, 24);
    output_edit_.SetRect(fld_x, y, std::max(80, fld_w - browse_w - 6), 24);
    browse_output_btn_.SetRect(fld_x + std::max(80, fld_w - browse_w - 6) + 6, y, browse_w, 24);
    y += 28;

    profile_lbl_.SetRect(pad, y, lbl_w, 24);
    profile_.SetRect(fld_x, y, fld_w, 24);
    y += 28;

    if (!batch_) {
        track_title_lbl_.SetRect(pad, y, lbl_w, 24);
        track_title_edit_.SetRect(fld_x, y, fld_w, 24);
        y += 28;
    }

    artist_lbl_.SetRect(pad, y, lbl_w, 24);
    artist_edit_.SetRect(fld_x, y, fld_w, 24);
    y += 28;

    album_lbl_.SetRect(pad, y, lbl_w, 24);
    album_edit_.SetRect(fld_x, y, fld_w, 24);
    y += 28;

    year_lbl_.SetRect(pad, y, lbl_w, 24);
    year_edit_.SetRect(fld_x, y, fld_w, 24);
    y += 28;

    artwork_lbl_.SetRect(pad, y, lbl_w, 24);
    artwork_edit_.SetRect(fld_x, y, std::max(80, fld_w - browse_w - 6), 24);
    browse_artwork_btn_.SetRect(fld_x + std::max(80, fld_w - browse_w - 6) + 6, y, browse_w, 24);
    y += 28;

    if (batch_) {
        recursive_chk_.SetRect(pad, y, w, 22);
        y += 26;
    }

    artwork_status_.SetRect(pad, y, w, 20);
    y += 24;

    const int half_w = (w - 8) / 2;
    lookup_btn_.SetRect(pad, y, half_w, 26);
    manual_search_toggle_.SetRect(pad + half_w + 8, y, w - half_w - 8, 26);
    y += 32;

    if (manual_search_.IsShown()) {
        manual_search_.SetRect(pad, y, w, 294);
        y += 300;
    }

    footer_note_.SetRect(pad, y, w, 34);
    y += 38;

    start_btn_.SetRect(pad, y, w, 28);
    y += 34;
    cancel_btn_.SetRect(pad, y, w, 26);
}

std::string UppConversionPage::selected_profile() const {
    return to_std(profile_.GetValue());
}

std::string UppConversionPage::selected_encoder_backend() const {
    if (access_.selected_encoder_backend) {
        return normalize_encoder_backend_id(access_.selected_encoder_backend());
    }
    if (access_.store) {
        return normalize_encoder_backend_id(access_.store->get_string("conversion/encoder_backend", ZLAF_BACKEND_V6_STANDARD));
    }
    return ZLAF_BACKEND_V6_STANDARD;
}

void UppConversionPage::refresh_encoder_notice() {
    const std::string bid = selected_encoder_backend();
    const std::string budget = format_encoder_budget_notice(bid);
    const std::string gen = encoder_generation_ui_label(bid);
    const std::string container = encoder_container_ui_label(bid);
    encoder_notice_.SetLabel(to_upp(
        "Active encoder generation: " + gen + " (writes " + container + " container).\n" +
        budget + " Existing files are never overwritten.\n"
        "Cancellation stops worker pools and cleans staging buffers promptly; completed files are retained."
    ));
    update_buttons();
}

void UppConversionPage::update_buttons() {
    const bool busy = player_ && player_->has_job("Task");
    if (batch_) {
        const bool ov_en = !busy && access_.get_toggle && access_.get_toggle("batch_override_tags_var");
        artist_edit_.Enable(ov_en);
        album_edit_.Enable(ov_en);
        year_edit_.Enable(ov_en);
    } else {
        track_title_edit_.Enable(!busy);
        artist_edit_.Enable(!busy);
        album_edit_.Enable(!busy);
        year_edit_.Enable(!busy);
    }
    const auto spec = get_encoder_backend_spec(selected_encoder_backend());
    const bool prof_en = !busy && spec.supports_profile_selection;
    profile_.Enable(prof_en);
    profile_lbl_.Enable(prof_en);
    start_btn_.Enable(!busy);
    lookup_btn_.Enable(!busy);
    manual_search_toggle_.Enable(!busy);
    cancel_btn_.Enable(busy || (player_ && player_->has_job("ManualArtPreview")));
    manual_search_.update_buttons();
}

void UppConversionPage::set_source_path(std::string_view raw_path) {
    const std::string path = trim_ascii(raw_path);
    if (path.empty()) return;
    std::error_code ec;
    const auto fp = u8_to_path(path);
    if (!std::filesystem::exists(fp, ec)) return;

    if (batch_) {
        if (!std::filesystem::is_directory(fp, ec)) return;
        source_edit_.SetData(to_upp(path_to_native_u8(fp)));
        if (trim_ascii(to_std(output_edit_.GetData())).empty()) {
            const std::string folder_name = path_to_u8(fp.filename());
            if (has_configured_default_output_folder(access_.store)) {
                output_edit_.SetData(to_upp(path_to_native_u8(u8_to_path(default_output_folder(access_.store)) / u8_to_path(folder_name + " - 7ZLAF"))));
            } else {
                output_edit_.SetData(to_upp(path_to_native_u8(fp) + " - 7ZLAF"));
            }
        }
        const uint64_t gen = hydrator_.begin_session();
        hydrated_ = HydratedTrackMeta{};
        hydrated_.generation_id = gen;
        MetadataHydrator::upgrade_field(hydrated_.album, path_to_u8(fp.filename()), MetaProvenance::FilenameHeuristic);
        title_user_dirty_ = artist_user_dirty_ = album_user_dirty_ = year_user_dirty_ = false;
        album_edit_.SetData(to_upp(hydrated_.album.value));
    } else {
        if (!std::filesystem::is_regular_file(fp, ec)) return;
        source_edit_.SetData(to_upp(path_to_native_u8(fp)));
        const auto base_out_dir = has_configured_default_output_folder(access_.store)
                                      ? u8_to_path(default_output_folder(access_.store))
                                      : fp.parent_path();
        output_edit_.SetData(to_upp(path_to_native_u8(base_out_dir / u8_to_path(path_to_u8(fp.stem()) + ".7ZLAF"))));
        title_user_dirty_ = artist_user_dirty_ = album_user_dirty_ = year_user_dirty_ = false;
        const uint64_t gen = hydrator_.begin_session();
        hydrated_ = hydrator_.hydrate_from_local(path_to_u8(fp), gen);
        track_title_edit_.SetData(to_upp(hydrated_.title.value));
        artist_edit_.SetData(to_upp(hydrated_.artist.value));
        album_edit_.SetData(to_upp(hydrated_.album.value));
        year_edit_.SetData(to_upp(hydrated_.year.value));
        if (!hydrated_.art.bytes.empty()) {
            manual_artwork_bytes_ = hydrated_.art.bytes;
            artwork_edit_.Clear();
            set_plain_label(
                artwork_status_,
                "Loaded artwork from " + hydrated_.art.source + " (" + std::to_string(hydrated_.art.bytes.size() / 1024) + " KB)."
            );
        }
    }
}

void UppConversionPage::browse_source() {
    void *hwnd = access_.owner_hwnd ? access_.owner_hwnd() : nullptr;
    if (batch_) {
        const std::string dir = pick_folder_dialog(hwnd, "Select source album folder", default_music_folder());
        if (!dir.empty()) set_source_path(dir);
    } else {
        const auto files = pick_open_files_dialog(
            hwnd,
            "Select audio file to convert",
            default_music_folder(),
            {{"Audio files", build_audio_open_filter_pattern(true)}, {"All files", "*.*"}},
            false
        );
        if (!files.empty()) set_source_path(files.front());
    }
}

void UppConversionPage::browse_output() {
    void *hwnd = access_.owner_hwnd ? access_.owner_hwnd() : nullptr;
    const std::string cur = trim_ascii(to_std(output_edit_.GetData()));
    const std::string start = cur.empty() ? default_output_folder(access_.store) : cur;
    if (batch_) {
        const std::string dir = pick_folder_dialog(hwnd, "Select output folder", start);
        if (!dir.empty()) output_edit_.SetData(to_upp(dir));
    } else {
        const std::string f = pick_save_file_dialog(
            hwnd,
            "Save .7ZLAF v5 file",
            start,
            "7ZLAF",
            {{"7ZLAF Lossless Audio", "*.7ZLAF;*.7zlaf"}}
        );
        if (!f.empty()) output_edit_.SetData(to_upp(f));
    }
}

void UppConversionPage::browse_artwork() {
    void *hwnd = access_.owner_hwnd ? access_.owner_hwnd() : nullptr;
    const auto files = pick_open_files_dialog(
        hwnd,
        "Select album artwork",
        default_music_folder(),
        {{"Images", "*.jpg;*.jpeg;*.png;*.webp;*.gif;*.bmp"}, {"All files", "*.*"}},
        false
    );
    if (files.empty()) return;
    manual_artwork_bytes_.clear();
    artwork_edit_.SetData(to_upp(files.front()));
    set_plain_label(artwork_status_, "Selected replacement artwork: " + path_to_u8(u8_to_path(files.front()).filename()));
    hydrator_.mark_user_edited(hydrated_, false, false, false, false, true);
}

void UppConversionPage::lookup_missing_online() {
    if (!player_) return;
    const std::string src = trim_ascii(to_std(source_edit_.GetData()));
    if (src.empty()) {
        const bool is_b = batch_;
        player_->run_job("Task", [is_b](CancellationToken &, const auto &, std::string &err) {
            err = is_b ? "Choose a source folder first." : "Choose a source audio file first.";
        });
        return;
    }
    std::string query = trim_ascii(to_std(artist_edit_.GetData()));
    const std::string ttl = batch_ ? "" : trim_ascii(to_std(track_title_edit_.GetData()));
    const std::string alb = trim_ascii(to_std(album_edit_.GetData()));
    if (!ttl.empty()) {
        if (!query.empty()) query.push_back(' ');
        query += ttl;
    } else if (!alb.empty()) {
        if (!query.empty()) query.push_back(' ');
        query += alb;
    } else {
        if (!query.empty()) query.push_back(' ');
        query += path_to_u8(u8_to_path(src).stem());
    }
    query = trim_ascii(query);

    auto holder = std::make_shared<std::vector<OnlineMetadataCandidate>>();
    const std::string mode = batch_ ? "album" : "single";
    const bool want_art = !access_.get_toggle || access_.get_toggle(batch_ ? "batch_embed_art_var" : "embed_art_var");
    const uint64_t expected_gen = hydrator_.current_generation();

    player_->run_job(
        "Task",
        [query, mode, want_art, holder](CancellationToken &cancel, const auto &progress, std::string &err_out) {
            *holder = search_online_metadata(query, mode, "itunes", nullptr, cancel, progress);
            if (holder->empty()) {
                err_out = "No online metadata matches found for '" + query + "'.";
                return;
            }
            if (want_art && !holder->front().art_urls.empty()) {
                progress("Downloading cover artwork...");
                holder->front().art_bytes = download_first_available_artwork(holder->front().art_urls, cancel);
            }
        },
        [this, holder, expected_gen]() {
            if (holder->empty() || hydrator_.current_generation() != expected_gen) return;
            const auto &m = holder->front();
            if (batch_ && access_.set_toggle && (!m.artist.empty() || !m.album.empty() || !m.year.empty())) {
                access_.set_toggle("batch_override_tags_var", true);
            }
            if (hydrated_.generation_id != expected_gen) {
                hydrated_ = HydratedTrackMeta{};
                hydrated_.generation_id = expected_gen;
            }
            hydrator_.merge_online(hydrated_, m, m.art_bytes, expected_gen);
            if (!artist_user_dirty_ && !artist_edit_.HasFocus()) artist_edit_.SetData(to_upp(hydrated_.artist.value));
            if (!album_user_dirty_ && !album_edit_.HasFocus()) album_edit_.SetData(to_upp(hydrated_.album.value));
            if (!year_user_dirty_ && !year_edit_.HasFocus()) year_edit_.SetData(to_upp(hydrated_.year.value));
            if (!batch_ && !title_user_dirty_ && !track_title_edit_.HasFocus()) track_title_edit_.SetData(to_upp(hydrated_.title.value));
            if (!hydrated_.art.bytes.empty() && manual_artwork_bytes_.empty()) {
                manual_artwork_bytes_ = hydrated_.art.bytes;
                artwork_edit_.Clear();
                set_plain_label(
                    artwork_status_,
                    "Online artwork loaded from " + m.source + " (" + std::to_string(hydrated_.art.bytes.size() / 1024) + " KB)."
                );
            }
            update_buttons();
        }
    );
}

void UppConversionPage::apply_manual_metadata(
    const OnlineMetadataCandidate &cand,
    const std::vector<uint8_t> &artwork
) {
    OnlineMetadataCandidate applied = cand;
    const uint64_t gen = hydrator_.begin_session();
    hydrated_ = HydratedTrackMeta{};
    hydrated_.generation_id = gen;
    hydrator_.merge_online(hydrated_, cand, artwork, gen);
    hydrator_.mark_user_edited(
        hydrated_,
        !cand.title.empty(),
        !cand.artist.empty(),
        !cand.album.empty(),
        !cand.year.empty(),
        !artwork.empty()
    );
    applied.title = hydrated_.title.value;
    applied.artist = hydrated_.artist.value;
    applied.album = hydrated_.album.value;
    applied.year = hydrated_.year.value;
    if (!hydrated_.art.bytes.empty()) applied.art_bytes = hydrated_.art.bytes;

    if (batch_) {
        if (access_.set_toggle) access_.set_toggle("batch_override_tags_var", true);
        artist_edit_.SetData(to_upp(applied.artist));
        album_edit_.SetData(to_upp(applied.album));
        year_edit_.SetData(to_upp(applied.year));
        artist_user_dirty_ = album_user_dirty_ = year_user_dirty_ = false;
    } else {
        if (!applied.title.empty()) track_title_edit_.SetData(to_upp(applied.title));
        if (!applied.artist.empty()) artist_edit_.SetData(to_upp(applied.artist));
        if (!applied.album.empty()) album_edit_.SetData(to_upp(applied.album));
        if (!applied.year.empty()) year_edit_.SetData(to_upp(applied.year));
        title_user_dirty_ = artist_user_dirty_ = album_user_dirty_ = year_user_dirty_ = false;
    }
    const auto &art = !applied.art_bytes.empty() ? applied.art_bytes : artwork;
    if (!art.empty()) {
        manual_artwork_bytes_ = art;
        artwork_edit_.Clear();
        set_plain_label(
            artwork_status_,
            "Applied manual search artwork from " + cand.source + " (" + std::to_string(art.size() / 1024) + " KB)."
        );
    }
    update_buttons();
}

void UppConversionPage::start_encode() {
    if (!player_) return;
    const std::string src = trim_ascii(to_std(source_edit_.GetData()));
    const std::string dst = trim_ascii(to_std(output_edit_.GetData()));
    if (src.empty() || dst.empty()) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "Select both source and output paths before converting.";
        });
        return;
    }

    const std::string backend_id = selected_encoder_backend();
    const std::string eff_profile = resolve_effective_encoder_profile(backend_id, selected_profile());
    const bool want_art = !access_.get_toggle || access_.get_toggle(batch_ ? "batch_embed_art_var" : "embed_art_var");
    const bool sidecar_on = access_.store && access_.store->get_bool("conversion/sidecar_cover_art", false);
    const bool want_override = !batch_ || (access_.get_toggle && access_.get_toggle("batch_override_tags_var"));
    const bool want_online_missing = batch_ && access_.get_toggle && access_.get_toggle("batch_online_missing_var");
    const bool rec = batch_ && (recursive_chk_.Get() != 0);
    const bool want_autoload = batch_ && (!access_.get_toggle || access_.get_toggle("batch_autoload_var"));

    const std::string ov_title = batch_ ? "" : trim_ascii(to_std(track_title_edit_.GetData()));
    const std::string ov_artist = trim_ascii(to_std(artist_edit_.GetData()));
    const std::string ov_album = trim_ascii(to_std(album_edit_.GetData()));
    const std::string ov_year = trim_ascii(to_std(year_edit_.GetData()));

    if (batch_ && want_override && ov_artist.empty() && ov_album.empty() && ov_year.empty()) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "Enter at least one batch tag override or disable the override setting.";
        });
        return;
    }

    std::vector<uint8_t> chosen_art = manual_artwork_bytes_;
    const std::string art_path_str = trim_ascii(to_std(artwork_edit_.GetData()));
    if (!art_path_str.empty()) {
        bool ok = false;
        chosen_art = read_binary_file(u8_to_path(art_path_str), &ok);
        if (!ok) {
            player_->run_job("Task", [art_path_str](CancellationToken &, const auto &, std::string &err) {
                err = "Cannot read selected artwork file: " + art_path_str;
            });
            return;
        }
    }

    EncoderLogBuffer *enc_log_ptr = &player_->encoder_log();
    std::error_code ec;

    if (!batch_) {
        const auto dst_fp = u8_to_path(dst);
        if (std::filesystem::exists(dst_fp, ec)) {
            player_->run_job("Task", [dst](CancellationToken &, const auto &, std::string &err) {
                err = "Output already exists (existing files are never overwritten): " + dst;
            });
            return;
        }
        if (access_.set_taskbar_progress) access_.set_taskbar_progress(0, 100, true);
        player_->run_job(
            "Task",
            [=](CancellationToken &cancel, const auto &progress, std::string &err_out) {
                std::error_code lec;
                const auto s_abs = std::filesystem::absolute(u8_to_path(src), lec);
                const auto d_abs = std::filesystem::absolute(u8_to_path(dst), lec);
                const std::string src_u8 = path_to_u8(s_abs);
                const std::string dst_u8 = path_to_u8(d_abs);

                TrackMetadataInfo base = inspect_audio_tags_and_art(src_u8);
                if (!ov_title.empty()) base.tags["title"] = ov_title;
                if (!ov_artist.empty()) base.tags["artist"] = ov_artist;
                if (!ov_album.empty()) base.tags["album"] = ov_album;
                if (!ov_year.empty()) base.tags["year"] = ov_year;

                const std::vector<uint8_t> art =
                    (want_art || sidecar_on) ? (!chosen_art.empty() ? chosen_art : base.art_bytes) : std::vector<uint8_t>{};
                std::string sidecar_name;
                if (sidecar_on && !art.empty()) {
                    std::string sc_err;
                    sidecar_name = write_sidecar_7zart(
                        path_to_u8(d_abs.parent_path()),
                        art,
                        ov_album.empty() ? base.tag_value("album") : ov_album,
                        &sc_err
                    );
                    if (sidecar_name.empty()) {
                        err_out = sc_err.empty() ? "Failed to write cover.7zart" : sc_err;
                        return;
                    }
                }
                const std::string tjson = build_tags_json_compact(base.tags);
                auto c_prog = [](const char *msg, void *ud) {
                    auto *fn = static_cast<const std::function<void(const std::string &)> *>(ud);
                    if (fn && msg) (*fn)(msg);
                };

                zlaf_encode_options_t opts{};
                opts.backend = backend_id.c_str();
                opts.classic_profile = eff_profile.c_str();
                opts.tags_json = tjson.c_str();
                if (!art.empty()) {
                    opts.artwork_data = art.data();
                    opts.artwork_len = art.size();
                }
                if (!sidecar_name.empty()) opts.art_file = sidecar_name.c_str();
                opts.cancel_flag = &cancel.c_flag;
                opts.progress_cb = c_prog;
                opts.progress_user_data = const_cast<void *>(static_cast<const void *>(&progress));
                opts.source_path = src_u8.c_str();
                opts.event_cb = &EncoderLogBuffer::event_trampoline;
                opts.event_user_data = enc_log_ptr;

                zlaf_encode_stats_t stats{};
                char cerr[512]{};
                const int rc = zlaf_convert_any_audio_to_v5_file(src_u8.c_str(), dst_u8.c_str(), 0, &opts, &stats, cerr, sizeof(cerr));
                if (rc != ZLAF_OK) {
                    if (!cancel.is_cancelled()) {
                        err_out = cerr[0] ? std::string(cerr) : std::string(zlaf_status_message(rc));
                    }
                    return;
                }
                char sbuf[512]{};
                std::snprintf(
                    sbuf, sizeof(sbuf),
                    "Encoded & SHA-256 verified %s (-%.1f%%, %d workers, %.2fs).",
                    path_to_u8(d_abs.filename()).c_str(),
                    stats.savings_pct,
                    static_cast<int>(stats.budget.effective_workers),
                    stats.elapsed_sec
                );
                progress(sbuf);
            },
            [this]() {
                if (access_.set_taskbar_progress) access_.set_taskbar_progress(0, 0, false);
            }
        );
        return;
    }

    /* Batch folder conversion */
    const auto src_dir = std::filesystem::absolute(u8_to_path(src), ec).lexically_normal();
    const auto dst_dir = std::filesystem::absolute(u8_to_path(dst), ec).lexically_normal();
    if (!std::filesystem::exists(src_dir, ec) || !std::filesystem::is_directory(src_dir, ec)) {
        player_->run_job("Task", [src](CancellationToken &, const auto &, std::string &err) {
            err = "Source folder not found: " + src;
        });
        return;
    }
    const std::string src_low = ascii_to_lower(path_to_u8(src_dir));
    const std::string dst_low = ascii_to_lower(path_to_u8(dst_dir));
    if (dst_low == src_low || dst_low.starts_with(src_low + "\\") || dst_low.starts_with(src_low + "/")) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "Choose an output folder outside the source folder.";
        });
        return;
    }

    auto outputs_created = std::make_shared<std::vector<std::string>>();
    if (access_.set_taskbar_progress) access_.set_taskbar_progress(0, 100, true);

    player_->run_job(
        "Task",
        [=](CancellationToken &cancel, const auto &progress, std::string &err_out) {
            std::error_code lec;
            std::vector<std::filesystem::path> files;
            auto consider = [&](const std::filesystem::directory_entry &de) {
                std::error_code sec;
                const auto st = de.symlink_status(sec);
                if (sec || std::filesystem::is_symlink(st) || !std::filesystem::is_regular_file(st)) return;
                const std::string u8 = path_to_u8(de.path());
                if (is_supported_audio_extension(u8) && !ascii_iends_with(u8, ".7zlaf")) {
                    files.push_back(de.path());
                }
            };
            if (rec) {
                for (std::filesystem::recursive_directory_iterator it(
                         src_dir, std::filesystem::directory_options::skip_permission_denied, lec
                     ), end;
                     it != end && !lec;
                     it.increment(lec)) {
                    if (std::filesystem::is_symlink(it->symlink_status(lec))) {
                        it.disable_recursion_pending();
                        lec.clear();
                        continue;
                    }
                    consider(*it);
                }
            } else {
                for (std::filesystem::directory_iterator it(
                         src_dir, std::filesystem::directory_options::skip_permission_denied, lec
                     ), end;
                     it != end && !lec;
                     it.increment(lec)) {
                    consider(*it);
                }
            }
            std::sort(files.begin(), files.end(), [](const auto &a, const auto &b) {
                return ascii_to_lower(path_to_u8(a)) < ascii_to_lower(path_to_u8(b));
            });
            if (files.empty()) {
                err_out = "No convertible audio files found.";
                return;
            }

            std::set<std::string> seen_outputs;
            for (const auto &in_fp : files) {
                const auto rel = std::filesystem::relative(in_fp, src_dir, lec);
                const auto out_fp = (dst_dir / rel.parent_path() / u8_to_path(path_to_u8(rel.stem()) + ".7ZLAF")).lexically_normal();
                if (!seen_outputs.insert(ascii_to_lower(path_to_u8(out_fp))).second) {
                    err_out = "Source filenames would produce duplicate output names. Rename them before converting.";
                    return;
                }
            }

            int skipped = 0;
            for (size_t i = 0; i < files.size(); ++i) {
                if (cancel.is_cancelled()) return;
                const auto &in_fp = files[i];
                const std::string file_name = path_to_u8(in_fp.filename());
                const auto rel = std::filesystem::relative(in_fp, src_dir, lec);
                const auto out_sub = (dst_dir / rel.parent_path()).lexically_normal();
                const auto out_fp = out_sub / u8_to_path(path_to_u8(rel.stem()) + ".7ZLAF");

                if (std::filesystem::exists(out_fp, lec)) {
                    ++skipped;
                    progress("Skipping existing output: " + path_to_u8(out_fp.filename()));
                    continue;
                }

                progress("File " + std::to_string(i + 1) + "/" + std::to_string(files.size()) + ": " + file_name);
                const std::string in_u8 = path_to_u8(in_fp);
                TrackMetadataInfo tinfo = inspect_audio_tags_and_art(in_u8);

                std::string embedded_title;
                {
                    zlaf_media_tags_t raw_mt{};
                    if (zlaf_read_media_tags(in_u8.c_str(), &raw_mt) == ZLAF_OK) {
                        if (raw_mt.title[0]) embedded_title = trim_ascii(raw_mt.title);
                        zlaf_free_media_tags(&raw_mt);
                    }
                }

                if (want_override) {
                    if (!ov_artist.empty()) tinfo.tags["artist"] = ov_artist;
                    if (!ov_album.empty()) tinfo.tags["album"] = ov_album;
                    if (!ov_year.empty()) tinfo.tags["year"] = ov_year;
                }
                std::vector<uint8_t> art = want_art ? (!chosen_art.empty() ? chosen_art : tinfo.art_bytes) : std::vector<uint8_t>{};

                if (want_online_missing) {
                    const bool miss_artist = trim_ascii(tinfo.tag_value("artist")).empty();
                    const bool miss_album = trim_ascii(tinfo.tag_value("album")).empty();
                    const bool miss_year = trim_ascii(tinfo.tag_value("year")).empty();
                    const bool need_art = want_art && art.empty();
                    if (miss_artist || miss_album || miss_year || need_art) {
                        const std::string req_title = embedded_title;
                        const std::string req_artist = trim_ascii(tinfo.tag_value("artist"));
                        if (req_title.empty() || req_artist.empty()) {
                            err_out = "Online lookup for " + file_name + " requires both an existing title and artist; add tags or disable automatic lookup.";
                            return;
                        }
                        OnlineMetadataSearchHints hints;
                        hints.title = req_title;
                        hints.artist = req_artist;
                        hints.album = trim_ascii(tinfo.tag_value("album"));
                        if (tinfo.duration_sec > 0.0) {
                            hints.duration_ms = static_cast<int32_t>(std::min<double>(tinfo.duration_sec * 1000.0, static_cast<double>(INT32_MAX)));
                        }
                        const auto hits = search_online_metadata(req_artist + " " + req_title, "single", "itunes", nullptr, cancel, progress, &hints);
                        if (cancel.is_cancelled()) return;

                        const std::string want_t = norm_fold_ascii(req_title);
                        const std::string want_a = norm_fold_ascii(req_artist);
                        const std::string have_alb = norm_fold_ascii(tinfo.tag_value("album"));

                        std::vector<OnlineMetadataCandidate> matches;
                        std::set<std::string> distinct_album_years;
                        for (const auto &hit : hits) {
                            if (norm_fold_ascii(hit.title) == want_t &&
                                norm_fold_ascii(hit.artist) == want_a &&
                                (have_alb.empty() || norm_fold_ascii(hit.album) == have_alb)) {
                                matches.push_back(hit);
                                distinct_album_years.insert(norm_fold_ascii(hit.album) + "\x1F" + trim_ascii(hit.year));
                            }
                        }
                        if (matches.empty()) {
                            err_out = "No exact online match for " + file_name + "; no output was published for this track.";
                            return;
                        }
                        if (distinct_album_years.size() != 1) {
                            err_out = "Online matches for " + file_name + " have ambiguous albums or years; no output was published for this track.";
                            return;
                        }
                        const auto &match = matches.front();
                        if (miss_artist && !trim_ascii(match.artist).empty()) tinfo.tags["artist"] = trim_ascii(match.artist);
                        if (miss_album && !trim_ascii(match.album).empty()) tinfo.tags["album"] = trim_ascii(match.album);
                        if (miss_year && !trim_ascii(match.year).empty()) tinfo.tags["year"] = trim_ascii(match.year);
                        if (need_art && !match.art_urls.empty()) {
                            art = download_first_available_artwork(match.art_urls, cancel);
                            if (cancel.is_cancelled()) return;
                            RgbaImageBuffer decoded_check;
                            if (art.empty() || !platform::decode_image_bytes_rgba(art, decoded_check)) {
                                err_out = "Downloaded artwork for " + file_name + " is invalid; no output was published for this track.";
                                return;
                            }
                        }
                    }
                }

                std::filesystem::create_directories(out_sub, lec);
                std::vector<uint8_t> batch_art = art;
                if (sidecar_on && batch_art.empty()) batch_art = tinfo.art_bytes;
                std::string sidecar_name;
                if (sidecar_on && !batch_art.empty()) {
                    std::string sc_err;
                    sidecar_name = write_sidecar_7zart(path_to_u8(out_sub), batch_art, tinfo.tag_value("album"), &sc_err);
                    if (sidecar_name.empty()) {
                        err_out = sc_err.empty() ? "Failed to write cover.7zart" : sc_err;
                        return;
                    }
                }

                const std::string tjson = build_tags_json_compact(tinfo.tags);
                const std::string out_u8 = path_to_u8(out_fp);
                zlaf_encode_options_t opts{};
                opts.backend = backend_id.c_str();
                opts.classic_profile = eff_profile.c_str();
                opts.tags_json = tjson.c_str();
                if (!batch_art.empty() && (want_art || sidecar_on)) {
                    opts.artwork_data = batch_art.data();
                    opts.artwork_len = batch_art.size();
                }
                if (!sidecar_name.empty()) opts.art_file = sidecar_name.c_str();
                opts.cancel_flag = &cancel.c_flag;
                opts.event_cb = &EncoderLogBuffer::event_trampoline;
                opts.event_user_data = enc_log_ptr;

                zlaf_encode_stats_t stats{};
                char cerr[512]{};
                const int rc = zlaf_convert_any_audio_to_v5_file(in_u8.c_str(), out_u8.c_str(), 0, &opts, &stats, cerr, sizeof(cerr));
                if (rc != ZLAF_OK) {
                    if (!cancel.is_cancelled()) {
                        err_out = file_name + ": " + (cerr[0] ? std::string(cerr) : std::string(zlaf_status_message(rc)));
                    }
                    return;
                }
                outputs_created->push_back(out_u8);
            }
            progress("Converted " + std::to_string(outputs_created->size()) + " files; skipped " + std::to_string(skipped) + " existing outputs.");
        },
        [this, want_autoload, outputs_created]() {
            if (access_.set_taskbar_progress) access_.set_taskbar_progress(0, 0, false);
            if (want_autoload && add_files_to_queue_ && !outputs_created->empty()) {
                add_files_to_queue_(*outputs_created);
            }
        }
    );
}

/* ================= UppMetadataPage ================= */

UppMetadataPage::UppMetadataPage(PlayerController *player, PageSettingsAccess access)
    : player_(player), access_(std::move(access)) {

    Add(card_);

    editor_title_.SetLabel("Metadata editor (.7ZLAF v5)");
    editor_title_.SetFont(Upp::StdFont(16).Bold());
    card_.Add(editor_title_);

    notice_lbl_.SetLabel(
        "Writes a verified new file; the source is never modified. Enable tags or artwork in Settings -> Metadata. Empty tag fields remove those tags."
    );
    card_.Add(notice_lbl_);

    source_lbl_.SetLabel("Source .7ZLAF file");
    source_edit_.SetReadOnly();
    browse_source_btn_.SetLabel("Browse...");
    browse_source_btn_.WhenAction = [this]() { browse_source(); };
    card_.Add(source_lbl_);
    card_.Add(source_edit_);
    card_.Add(browse_source_btn_);

    output_lbl_.SetLabel("New .7ZLAF file");
    browse_output_btn_.SetLabel("Browse...");
    browse_output_btn_.WhenAction = [this]() { browse_output(); };
    card_.Add(output_lbl_);
    card_.Add(output_edit_);
    card_.Add(browse_output_btn_);

    title_lbl_.SetLabel("Title");
    artist_lbl_.SetLabel("Artist");
    album_lbl_.SetLabel("Album");
    year_lbl_.SetLabel("Year");
    card_.Add(title_lbl_);
    card_.Add(title_edit_);
    card_.Add(artist_lbl_);
    card_.Add(artist_edit_);
    card_.Add(album_lbl_);
    card_.Add(album_edit_);
    card_.Add(year_lbl_);
    card_.Add(year_edit_);

    provenance_lbl_.SetLabel("Encoder provenance");
    provenance_val_.SetLabel("Not loaded");
    card_.Add(provenance_lbl_);
    card_.Add(provenance_val_);

    artwork_lbl_.SetLabel("Replacement artwork (optional)");
    artwork_edit_.SetReadOnly();
    browse_artwork_btn_.SetLabel("Browse...");
    browse_artwork_btn_.WhenAction = [this]() { browse_artwork(); };
    card_.Add(artwork_lbl_);
    card_.Add(artwork_edit_);
    card_.Add(browse_artwork_btn_);

    remove_art_chk_.SetLabel("Remove embedded artwork");
    card_.Add(remove_art_chk_);

    art_status_.SetLabel("Load a v5 file to inspect its embedded artwork.");
    card_.Add(art_status_);

    save_btn_.SetLabel("Save edited copy");
    save_btn_.WhenAction = [this]() { save_copy(); };
    card_.Add(save_btn_);

    cancel_btn_.SetLabel("Cancel operation");
    cancel_btn_.Disable();
    cancel_btn_.WhenAction = [this]() { if (player_) player_->cancel_jobs(); };
    card_.Add(cancel_btn_);

    refresh_encoder_version_labels(ZLAF_BACKEND_V6_STANDARD);
    update_buttons();
}

void UppMetadataPage::apply_theme(const UppAeroPalette &pal) {
    card_.set_palette(pal);
    editor_title_.SetInk(pal.text_primary);
    notice_lbl_.SetInk(pal.text_muted);
    source_lbl_.SetInk(pal.text_primary);
    output_lbl_.SetInk(pal.text_primary);
    title_lbl_.SetInk(pal.text_primary);
    artist_lbl_.SetInk(pal.text_primary);
    album_lbl_.SetInk(pal.text_primary);
    year_lbl_.SetInk(pal.text_primary);
    provenance_lbl_.SetInk(pal.text_primary);
    provenance_val_.SetInk(pal.text_muted);
    artwork_lbl_.SetInk(pal.text_primary);
    art_status_.SetInk(pal.text_muted);
    remove_art_chk_.SetColor(pal.text_primary);
    const Upp::Image fld_ico = render_svg_icon_transparent(assets::kSvgFolder_cstr(), 13, pal.text_primary);
    browse_source_btn_.SetImage(fld_ico);
    browse_output_btn_.SetImage(fld_ico);
    browse_artwork_btn_.SetImage(fld_ico);
    save_btn_.SetImage(render_svg_icon_transparent(assets::kSvgSave_cstr(), 14, pal.accent));
    cancel_btn_.SetImage(render_svg_icon_transparent(assets::kSvgClose_cstr(), 13, pal.text_primary));
}

void UppMetadataPage::Layout() {
    const Upp::Size sz = GetSize();
    const int margin = 14;
    const int cw = std::max(320, sz.cx - 2 * margin);
    const int ch = std::max(320, sz.cy - 2 * margin);
    card_.SetRect(margin, margin, cw, ch);

    const int pad = 16;
    const int w = std::max(260, cw - 2 * pad);
    const int lbl_w = 195;
    const int fld_x = pad + lbl_w + 8;
    const int fld_w = std::max(100, w - lbl_w - 8);
    const int browse_w = 88;
    int y = 12;

    editor_title_.SetRect(pad, y, w, 24);
    y += 28;
    notice_lbl_.SetRect(pad, y, w, 26);
    y += 32;

    source_lbl_.SetRect(pad, y, lbl_w, 24);
    source_edit_.SetRect(fld_x, y, std::max(80, fld_w - browse_w - 6), 24);
    browse_source_btn_.SetRect(fld_x + std::max(80, fld_w - browse_w - 6) + 6, y, browse_w, 24);
    y += 28;

    output_lbl_.SetRect(pad, y, lbl_w, 24);
    output_edit_.SetRect(fld_x, y, std::max(80, fld_w - browse_w - 6), 24);
    browse_output_btn_.SetRect(fld_x + std::max(80, fld_w - browse_w - 6) + 6, y, browse_w, 24);
    y += 28;

    title_lbl_.SetRect(pad, y, lbl_w, 24);
    title_edit_.SetRect(fld_x, y, fld_w, 24);
    y += 28;

    artist_lbl_.SetRect(pad, y, lbl_w, 24);
    artist_edit_.SetRect(fld_x, y, fld_w, 24);
    y += 28;

    album_lbl_.SetRect(pad, y, lbl_w, 24);
    album_edit_.SetRect(fld_x, y, fld_w, 24);
    y += 28;

    year_lbl_.SetRect(pad, y, lbl_w, 24);
    year_edit_.SetRect(fld_x, y, fld_w, 24);
    y += 28;

    provenance_lbl_.SetRect(pad, y, lbl_w, 24);
    provenance_val_.SetRect(fld_x, y, fld_w, 24);
    y += 28;

    artwork_lbl_.SetRect(pad, y, lbl_w, 24);
    artwork_edit_.SetRect(fld_x, y, std::max(80, fld_w - browse_w - 6), 24);
    browse_artwork_btn_.SetRect(fld_x + std::max(80, fld_w - browse_w - 6) + 6, y, browse_w, 24);
    y += 28;

    remove_art_chk_.SetRect(pad, y, w, 22);
    y += 26;

    art_status_.SetRect(pad, y, w, 22);
    y += 28;

    save_btn_.SetRect(pad, y, w, 28);
    y += 34;
    cancel_btn_.SetRect(pad, y, w, 26);
}

void UppMetadataPage::refresh_encoder_version_labels(std::string_view backend_id) {
    const std::string gen = encoder_generation_ui_label(backend_id);
    const std::string container = encoder_container_ui_label(backend_id);
    editor_title_.SetLabel(to_upp("Metadata editor (" + container + " container; Settings encoder " + gen + ")"));
}

void UppMetadataPage::update_buttons() {
    const bool busy = player_ && player_->has_job("Task");
    save_btn_.Enable(!busy);
    cancel_btn_.Enable(busy);
}

void UppMetadataPage::browse_source() {
    void *hwnd = access_.owner_hwnd ? access_.owner_hwnd() : nullptr;
    const auto files = pick_open_files_dialog(
        hwnd,
        "Open .7ZLAF v5 file",
        default_music_folder(),
        {{"7ZLAF files", "*.7ZLAF;*.7zlaf"}},
        false
    );
    if (!files.empty()) load_source(files.front());
}

void UppMetadataPage::load_source(std::string_view raw_path) {
    std::error_code ec;
    const auto fp = u8_to_path(trim_ascii(raw_path));
    if (!std::filesystem::exists(fp, ec)) return;
    const auto abs = std::filesystem::absolute(fp, ec);
    source_edit_.SetData(to_upp(path_to_native_u8(abs)));
    const auto out_dir = has_configured_default_output_folder(access_.store)
                             ? u8_to_path(default_output_folder(access_.store))
                             : abs.parent_path();
    output_edit_.SetData(to_upp(path_to_native_u8(out_dir / u8_to_path(path_to_u8(abs.stem()) + " (edited).7ZLAF"))));
    artwork_edit_.Clear();
    remove_art_chk_.Set(0);

    const std::string u8 = path_to_u8(abs);
    zlaf_probe_info_t probe{};
    if (zlaf_probe_file(u8.c_str(), 1, &probe) != ZLAF_OK || probe.version != 5) {
        zlaf_free_probe_info(&probe);
        if (player_) {
            player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
                err = "Metadata editing supports valid .7ZLAF v5 files only.";
            });
        }
        return;
    }

    std::map<std::string, std::string> tmap;
    if (probe.tags_json && probe.tags_json_len > 0) {
        JsonValue doc;
        if (parse_json(std::string_view(probe.tags_json, probe.tags_json_len), doc) && doc.is_object()) {
            for (const auto &[k, v] : doc.as_object()) tmap[k] = v.as_string();
        }
    }
    title_edit_.SetData(to_upp(tmap["title"]));
    artist_edit_.SetData(to_upp(tmap["artist"]));
    album_edit_.SetData(to_upp(tmap["album"]));
    year_edit_.SetData(to_upp(tmap["year"]));

    std::string gen = trim_ascii(probe.encoder_generation);
    std::string backend = trim_ascii(probe.encoder_backend);
    std::string mode = trim_ascii(probe.encoder_mode);
    if (gen.empty()) gen = trim_ascii(tmap["encoder_generation"]);
    if (backend.empty()) backend = trim_ascii(tmap["encoder_backend"]);
    if (mode.empty()) mode = trim_ascii(tmap["encoder_mode"]);
    if (!gen.empty() || !backend.empty() || !mode.empty()) {
        std::vector<std::string> parts;
        if (!gen.empty()) parts.push_back(gen);
        if (!mode.empty()) parts.push_back(mode);
        else if (!backend.empty()) parts.push_back(backend);
        set_plain_label(provenance_val_, join_middle_dots(parts) + " (read-only; preserved on save)");
    } else {
        provenance_val_.SetText("Unmarked / classic container (no V6 encoder_generation tags)");
    }

    if (probe.artwork_len > 0) {
        const std::string mime = probe.artwork_mime[0] ? probe.artwork_mime : "image";
        set_plain_label(
            art_status_,
            "Embedded artwork found (" + std::to_string(probe.artwork_len) + " bytes, " + mime + ") and kept unless replaced or removed."
        );
    } else {
        art_status_.SetText("No embedded artwork found in source .7ZLAF v5 file.");
    }
    zlaf_free_probe_info(&probe);
}

void UppMetadataPage::browse_output() {
    void *hwnd = access_.owner_hwnd ? access_.owner_hwnd() : nullptr;
    const std::string cur = trim_ascii(to_std(output_edit_.GetData()));
    const std::string f = pick_save_file_dialog(
        hwnd,
        "Save edited .7ZLAF v5 copy",
        cur.empty() ? default_output_folder(access_.store) : cur,
        "7ZLAF",
        {{"7ZLAF files", "*.7ZLAF;*.7zlaf"}}
    );
    if (!f.empty()) output_edit_.SetData(to_upp(f));
}

void UppMetadataPage::browse_artwork() {
    void *hwnd = access_.owner_hwnd ? access_.owner_hwnd() : nullptr;
    const auto files = pick_open_files_dialog(
        hwnd,
        "Choose replacement artwork",
        default_music_folder(),
        {{"Images", "*.jpg;*.jpeg;*.png;*.webp;*.gif;*.bmp"}, {"All files", "*.*"}},
        false
    );
    if (!files.empty()) {
        artwork_edit_.SetData(to_upp(files.front()));
        remove_art_chk_.Set(0);
    }
}

void UppMetadataPage::save_copy() {
    if (!player_) return;
    const std::string src = trim_ascii(to_std(source_edit_.GetData()));
    const std::string dst = trim_ascii(to_std(output_edit_.GetData()));
    if (src.empty() || dst.empty()) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "Select both source and new output .7ZLAF files.";
        });
        return;
    }
    std::error_code ec;
    const auto s_abs = std::filesystem::absolute(u8_to_path(src), ec).lexically_normal();
    const auto d_abs = std::filesystem::absolute(u8_to_path(dst), ec).lexically_normal();
    if (ascii_iequals(path_to_u8(s_abs), path_to_u8(d_abs))) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "Choose a new output file; the source cannot be overwritten.";
        });
        return;
    }
    if (std::filesystem::exists(d_abs, ec)) {
        player_->run_job("Task", [dst](CancellationToken &, const auto &, std::string &err) {
            err = "Output already exists: " + dst;
        });
        return;
    }
    if (!ascii_iequals(path_to_u8(d_abs.extension()), ".7zlaf")) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "The output file must have a .7ZLAF extension.";
        });
        return;
    }

    const bool do_tags = !access_.get_toggle || access_.get_toggle("apply_tags_var");
    const bool do_art = !access_.get_toggle || access_.get_toggle("apply_art_var");
    if (!do_tags && !do_art) {
        player_->run_job("Task", [](CancellationToken &, const auto &, std::string &err) {
            err = "Enable Apply metadata tags or Apply album art in Settings.";
        });
        return;
    }

    std::map<std::string, std::string> new_tags;
    new_tags["title"] = trim_ascii(to_std(title_edit_.GetData()));
    new_tags["artist"] = trim_ascii(to_std(artist_edit_.GetData()));
    new_tags["album"] = trim_ascii(to_std(album_edit_.GetData()));
    new_tags["year"] = trim_ascii(to_std(year_edit_.GetData()));

    const bool rem_art = do_art && (remove_art_chk_.Get() != 0);
    const std::string art_path = (do_art && !rem_art) ? trim_ascii(to_std(artwork_edit_.GetData())) : std::string{};
    const std::string src_u8 = path_to_u8(s_abs);
    const std::string dst_u8 = path_to_u8(d_abs);

    player_->run_job(
        "Task",
        [=](CancellationToken &, const auto &progress, std::string &err_out) {
            progress("Updating metadata and verifying encoded audio payload is unchanged...");
            std::string tjson;
            if (do_tags) {
                zlaf_probe_info_t p{};
                JsonObject merged;
                if (zlaf_probe_file(src_u8.c_str(), 0, &p) == ZLAF_OK && p.tags_json && p.tags_json_len > 0) {
                    JsonValue doc;
                    if (parse_json(std::string_view(p.tags_json, p.tags_json_len), doc) && doc.is_object()) {
                        merged = doc.as_object();
                    }
                }
                zlaf_free_probe_info(&p);
                for (const auto &[k, v] : new_tags) {
                    if (v.empty()) merged.erase(k);
                    else merged[k] = JsonValue(v);
                }
                tjson = serialize_json(JsonValue(std::move(merged)), false);
            }

            std::vector<uint8_t> art_bytes;
            if (!art_path.empty()) {
                bool ok = false;
                art_bytes = read_binary_file(u8_to_path(art_path), &ok);
                RgbaImageBuffer dec_chk;
                if (!ok || art_bytes.empty() || !platform::decode_image_bytes_rgba(art_bytes, dec_chk)) {
                    err_out = "Replacement artwork is not a valid decodable image.";
                    return;
                }
            }

            const int rc = zlaf_update_v5_metadata_file(
                src_u8.c_str(),
                dst_u8.c_str(),
                0,
                do_tags ? tjson.c_str() : nullptr,
                !art_bytes.empty() ? art_bytes.data() : nullptr,
                art_bytes.size(),
                rem_art ? 1 : 0
            );
            if (rc != ZLAF_OK) {
                err_out = std::string("Metadata save failed: ") + zlaf_status_message(rc);
                return;
            }
            progress("Saved verified .7ZLAF v5 copy: " + path_to_u8(u8_to_path(dst_u8).filename()));
        }
    );
}

} // namespace zlaf::upp
