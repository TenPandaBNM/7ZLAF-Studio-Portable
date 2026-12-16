#include "upp/zlaf_upp_dialogs.hpp"
#include "zlaf_upp_embedded_assets.hpp"

#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>

namespace zlaf::upp {

namespace {

std::string fmt_mm_ss(double seconds) {
    const int total = std::max(0, static_cast<int>(std::lround(seconds)));
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%d:%02d", total / 60, total % 60);
    return buf;
}

std::string default_benchmark_log_dir(const zlaf::studio::SettingsStore *settings) {
    if (settings) {
        const std::string saved = settings->get_string("benchmark/log_dir", "");
        if (!saved.empty()) return saved;
        if (settings->is_isolated()) {
            const auto p = settings->file_path().parent_path() / "7ZLAF Benchmarks";
            return zlaf::studio::path_to_native_u8(p);
        }
    }
    std::filesystem::path base = zlaf::studio::u8_to_path(zlaf::studio::default_music_folder()).parent_path();
    if (base.empty()) {
        std::error_code ec;
        base = std::filesystem::temp_directory_path(ec);
    }
    return zlaf::studio::path_to_native_u8(base / "Documents" / "7ZLAF Benchmarks");
}

std::string windows_upp_license_summary() {
    std::string s;
    s += "7ZLAF Studio & lib7zlaf: MIT License (Copyright (c) 2026 TenPandaBNM & Contributors)\n";
    s += "Desktop UI Toolkit: Ultimate++ v2026.1 (Core, Draw, Painter, RichText, CtrlCore, CtrlLib) -- BSD-2-Clause\n";
    s += "Compression Engine: XZ Utils / liblzma ";
    s += (zlaf_lzma_version_string() ? zlaf_lzma_version_string() : "5.8.5");
    s += " -- BSD Zero Clause License (0BSD)\n";
    s += "Hardware Inventory: lfreist/hwinfo -- MIT License; PCI ID Database -- BSD-3-Clause\n";
    s += "Icons from SVG Repo (https://www.svgrepo.com): Orchid Line Interface Icons by Orchid -- MIT License\n";
    s += "Image & Stream Plugins: zlib -- Zlib License; libpng -- libpng-2.0; LZ4 & xxHash -- BSD-2-Clause";
    return s;
}

int category_to_tab_index(std::string_view cat) noexcept {
    if (cat == "Appearance") return 0;
    if (cat == "Playback") return 1;
    if (cat == "CD ripper") return 2;
    if (cat == "Conversion") return 3;
    if (cat == "Batch converter") return 4;
    if (cat == "Metadata") return 5;
    if (cat == "Diagnostics") return 6;
    if (cat == "System info") return 7;
    return 0;
}

void style_doc_edit(Upp::DocEdit &ed, const UppAeroPalette &pal, bool monospace = true) {
    ed.SetReadOnly();
    ed.SetFont(monospace ? Upp::Monospace(11) : Upp::StdFont(11));
    ed.SetColor(Upp::LineEdit::PAPER_NORMAL, pal.input_bg);
    ed.SetColor(Upp::LineEdit::PAPER_READONLY, pal.input_bg);
    ed.SetColor(Upp::LineEdit::INK_NORMAL, pal.input_fg);
}

struct BenchProgressCtx {
    const std::function<void(const std::string &)> *fn = nullptr;
};

void bench_progress_trampoline(const char *stage, void *ud) {
    auto *ctx = static_cast<BenchProgressCtx *>(ud);
    if (!ctx || !ctx->fn || !(*ctx->fn)) return;
    (*ctx->fn)(std::string("Encoder benchmark: ") + (stage ? stage : ""));
}

} // namespace

std::string html_changelog_to_plain_text(std::string_view html) {
    std::string stripped;
    stripped.reserve(html.size());

    auto ieq_prefix = [](std::string_view sv, std::string_view pfx) {
        if (sv.size() < pfx.size()) return false;
        for (size_t i = 0; i < pfx.size(); ++i) {
            char a = sv[i];
            if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
            if (a != pfx[i]) return false;
        }
        return true;
    };

    size_t i = 0;
    while (i < html.size()) {
        if (html[i] == '<') {
            const std::string_view rem = html.substr(i);
            if (ieq_prefix(rem, "<style")) {
                const size_t end = rem.find("</style>");
                const size_t end2 = rem.find("</STYLE>");
                const size_t cut = std::min(end, end2);
                if (cut != std::string_view::npos) {
                    i += cut + 8;
                    continue;
                }
            }
            if (ieq_prefix(rem, "<script")) {
                const size_t end = rem.find("</script>");
                const size_t end2 = rem.find("</SCRIPT>");
                const size_t cut = std::min(end, end2);
                if (cut != std::string_view::npos) {
                    i += cut + 9;
                    continue;
                }
            }
            if (ieq_prefix(rem, "<title")) {
                const size_t end = rem.find("</title>");
                if (end != std::string_view::npos) {
                    i += end + 8;
                    continue;
                }
            }
            const size_t close = rem.find('>');
            if (close == std::string_view::npos) break;
            const std::string_view tag = rem.substr(1, close - 1);
            if (ieq_prefix(tag, "br") || ieq_prefix(tag, "/p") || ieq_prefix(tag, "/div") ||
                ieq_prefix(tag, "/tr") || ieq_prefix(tag, "/li")) {
                stripped.push_back('\n');
            } else if (ieq_prefix(tag, "h1") || ieq_prefix(tag, "h2") || ieq_prefix(tag, "h3") ||
                       ieq_prefix(tag, "h4")) {
                stripped += "\n\n";
            } else if (ieq_prefix(tag, "/h1") || ieq_prefix(tag, "/h2") || ieq_prefix(tag, "/h3") ||
                       ieq_prefix(tag, "/h4")) {
                stripped += "\n------------------------------------------------------------\n";
            } else if (ieq_prefix(tag, "li")) {
                stripped += "\n  * ";
            } else if (ieq_prefix(tag, "td") || ieq_prefix(tag, "th")) {
                stripped += "  ";
            }
            i += close + 1;
            continue;
        }
        if (html[i] == '&') {
            const std::string_view rem = html.substr(i);
            const size_t semi = rem.find(';');
            if (semi != std::string_view::npos && semi <= 12) {
                const std::string_view ent = rem.substr(0, semi + 1);
                if (ent == "&amp;") stripped += "&";
                else if (ent == "&lt;") stripped += "<";
                else if (ent == "&gt;") stripped += ">";
                else if (ent == "&quot;") stripped += "\"";
                else if (ent == "&#39;" || ent == "&apos;") stripped += "'";
                else if (ent == "&nbsp;") stripped += " ";
                else if (ent == "&mdash;") stripped += " -- ";
                else if (ent == "&ndash;") stripped += "-";
                else if (ent == "&bull;" || ent == "&middot;") stripped += " * ";
                else if (ent == "&rarr;") stripped += " -> ";
                else stripped.append(ent.data(), ent.size());
                i += semi + 1;
                continue;
            }
        }
        if (html[i] == '\r') {
            ++i;
            continue;
        }
        stripped.push_back(html[i]);
        ++i;
    }

    /* Normalize whitespace runs within lines while preserving line breaks */
    std::string out;
    out.reserve(stripped.size());
    int consecutive_newlines = 0;
    size_t pos = 0;
    while (pos < stripped.size()) {
        const size_t nl = stripped.find('\n', pos);
        const std::string_view raw_line = (nl == std::string::npos)
                                              ? std::string_view(stripped).substr(pos)
                                              : std::string_view(stripped).substr(pos, nl - pos);
        pos = (nl == std::string::npos) ? stripped.size() : (nl + 1);

        std::string line;
        bool prev_space = false;
        size_t leading = 0;
        while (leading < raw_line.size() && (raw_line[leading] == ' ' || raw_line[leading] == '\t')) {
            ++leading;
        }
        const bool is_bullet = (raw_line.substr(0, std::min<size_t>(4, raw_line.size())) == "  * ");
        if (is_bullet) line += "  ";
        for (size_t k = leading; k < raw_line.size(); ++k) {
            const char c = raw_line[k];
            if (c == ' ' || c == '\t') {
                if (!prev_space) {
                    line.push_back(' ');
                    prev_space = true;
                }
            } else {
                line.push_back(c);
                prev_space = false;
            }
        }
        while (!line.empty() && line.back() == ' ') line.pop_back();
        if (line.empty()) {
            if (!out.empty() && consecutive_newlines < 2) {
                out.push_back('\n');
                ++consecutive_newlines;
            }
        } else {
            out += line;
            out.push_back('\n');
            consecutive_newlines = 1;
        }
    }
    return zlaf::studio::trim_ascii(out);
}

/* =========================================================================
 * UppPlaybackOutputPanel
 * ========================================================================= */
UppPlaybackOutputPanel::UppPlaybackOutputPanel(
    zlaf::studio::PlayerController *player,
    zlaf::studio::SettingsStore *settings,
    std::function<bool(const char *)> get_toggle,
    std::function<void()> on_routing_updated
)
    : AeroCardPane(false)
    , player_(player)
    , settings_(settings)
    , get_toggle_(std::move(get_toggle))
    , on_routing_updated_(std::move(on_routing_updated)) {
    title_lbl_.SetLabel("Audio output endpoint (never silently switches devices on error):");
    refresh_btn_.SetLabel("Refresh audio devices");

    Add(title_lbl_);
    Add(device_combo_);
    Add(refresh_btn_);
    Add(status_lbl_);

    device_combo_.WhenAction = [this]() {
        if (updating_combo_) return;
        const std::string key = to_std(device_combo_.GetData());
        if (settings_) {
            settings_->set_string("playback/output_device", key);
            settings_->save();
        }
        sync_to_player();
    };
    refresh_btn_.WhenAction = [this]() { refresh_devices_now(); };
}

void UppPlaybackOutputPanel::set_endpoints(const std::vector<zlaf::studio::AudioEndpointChoice> &endpoints) {
    const std::string desired = settings_ ? settings_->get_string("playback/output_device", "") : "";

    std::vector<std::pair<std::string, std::string>> items;
    items.reserve(endpoints.size() + 2);
    items.emplace_back("", "System default output (shared mixer)");
    bool matched = desired.empty();
    for (const auto &ep : endpoints) {
        std::string label = ep.name;
        if (!ep.host_api.empty()) label += " [" + ep.host_api + "]";
        if (ep.is_default) label += " (default)";
        items.emplace_back(ep.key, std::move(label));
        if (!desired.empty() && ep.key == desired) matched = true;
    }
    if (!desired.empty() && !matched) {
        items.emplace_back(desired, desired + " (disconnected / unavailable)");
    }

    updating_combo_ = true;
    const bool changed = sync_droplist_if_changed(device_combo_, items, desired, true);
    updating_combo_ = false;
    endpoints_ = endpoints;
    if (changed) {
        sync_to_player();
    }
}

void UppPlaybackOutputPanel::refresh_devices_now() {
    set_endpoints(zlaf::studio::enumerate_audio_endpoints());
}

void UppPlaybackOutputPanel::sync_to_player() {
    if (!player_) return;
    const std::string key = settings_ ? settings_->get_string("playback/output_device", "") : to_std(device_combo_.GetData());
    std::string label = "System default output";
    for (const auto &ep : endpoints_) {
        if (ep.key == key) {
            label = ep.name;
            break;
        }
    }
    if (!key.empty() && label == "System default output") {
        label = key;
    }
    const bool excl = get_toggle_ ? get_toggle_("exclusive_var") : false;
    const bool c2 = get_toggle_ ? get_toggle_("cd_use_c2_var") : false;
    const bool cd_bp = get_toggle_ ? get_toggle_("cd_bitperfect_var") : true;
    player_->set_output_routing(key, label, excl);
    player_->set_cd_playback_options(c2, cd_bp);
    update_status_text();
    if (on_routing_updated_) on_routing_updated_();
}

void UppPlaybackOutputPanel::update_status_text() {
    if (!player_) return;
    set_plain_label(status_lbl_, player_->last_output_status());
}

void UppPlaybackOutputPanel::apply_theme(const UppAeroPalette &pal) {
    set_palette(pal);
    title_lbl_.SetInk(pal.text_primary).SetFont(Upp::StdFont(11).Bold());
    status_lbl_.SetInk(pal.text_muted).SetFont(Upp::StdFont(10));
    refresh_btn_.SetImage(render_svg_icon_transparent(assets::kSvgRefresh_cstr(), 13, pal.text_primary));
}

void UppPlaybackOutputPanel::Layout() {
    const Upp::Size sz = GetSize();
    const int pad = 10;
    const int w = std::max(100, sz.cx - 2 * pad);
    title_lbl_.SetRect(pad, 8, w, 18);
    const int btn_w = 158;
    device_combo_.SetRect(pad, 30, std::max(80, w - btn_w - 8), 24);
    refresh_btn_.SetRect(sz.cx - pad - btn_w, 30, btn_w, 24);
    status_lbl_.SetRect(pad, 58, w, 32);
}

/* =========================================================================
 * UppEncoderBenchmarkPanel
 * ========================================================================= */
UppEncoderBenchmarkPanel::UppEncoderBenchmarkPanel(
    zlaf::studio::PlayerController *player,
    zlaf::studio::SettingsStore *settings,
    std::function<void *()> owner_hwnd,
    std::function<std::string()> selected_backend,
    std::function<std::string()> selected_classic_profile
)
    : AeroCardPane(false)
    , player_(player)
    , settings_(settings)
    , owner_hwnd_(std::move(owner_hwnd))
    , selected_backend_(std::move(selected_backend))
    , selected_classic_profile_(std::move(selected_classic_profile)) {
    title_lbl_.SetText("Local Scored V6 / Classic Encoder Benchmark (1.00 - 10.00 | Local Only, Never Uploads)");
    note_lbl_.SetText(
        "Evaluates throughput, lossless compression ratio, and independent SHA-256 round-trip verification. "
        "Leave audio blank to use the built-in 14.0 s stereo reference fixture."
    );
    src_lbl_.SetLabel("Optional audio:");
    src_browse_btn_.SetLabel("Browse...");
    src_clear_btn_.SetLabel("Clear");
    log_lbl_.SetLabel("Benchmark logs:");
    log_browse_btn_.SetLabel("Browse...");
    run_btn_.SetLabel("Run encoder benchmark");
    cancel_btn_.SetLabel("Cancel benchmark");
    score_lbl_.SetLabel("Ready. Click 'Run encoder benchmark' to measure this machine.");

    log_dir_edit_.SetData(to_upp(default_benchmark_log_dir(settings_)));
    report_view_.Set(Upp::String(
        "No benchmark run in this session yet.\n"
        "Raw .txt and .json benchmark logs are saved locally to the folder above."
    ));

    Add(title_lbl_);
    Add(note_lbl_);
    Add(src_lbl_);
    Add(src_edit_);
    Add(src_browse_btn_);
    Add(src_clear_btn_);
    Add(log_lbl_);
    Add(log_dir_edit_);
    Add(log_browse_btn_);
    Add(run_btn_);
    Add(cancel_btn_);
    Add(score_lbl_);
    Add(report_view_);

    src_browse_btn_.WhenAction = [this]() { browse_audio(); };
    src_clear_btn_.WhenAction = [this]() { src_edit_.Clear(); };
    log_browse_btn_.WhenAction = [this]() { browse_log_dir(); };
    log_dir_edit_.WhenAction = [this]() {
        if (settings_) {
            settings_->set_string("benchmark/log_dir", zlaf::studio::trim_ascii(to_std(log_dir_edit_.GetData())));
        }
    };
    log_dir_edit_.WhenEnter = [this]() {
        if (settings_) {
            settings_->set_string("benchmark/log_dir", zlaf::studio::trim_ascii(to_std(log_dir_edit_.GetData())));
            settings_->save();
        }
    };
    run_btn_.WhenAction = [this]() { run_benchmark(); };
    cancel_btn_.WhenAction = [this]() {
        if (player_) player_->cancel_job("encoder_benchmark");
    };
    update_buttons();
}

void UppEncoderBenchmarkPanel::browse_audio() {
    void *hwnd = owner_hwnd_ ? owner_hwnd_() : nullptr;
    const auto picked = pick_open_files_dialog(
        hwnd,
        "Select optional benchmark audio file",
        zlaf::studio::default_music_folder(),
        {{"Audio files", "*.wav;*.flac;*.7zlaf;*.mp3;*.m4a;*.ogg;*.opus"}, {"All files", "*.*"}},
        false
    );
    if (!picked.empty()) {
        src_edit_.SetData(to_upp(picked.front()));
    }
}

void UppEncoderBenchmarkPanel::browse_log_dir() {
    void *hwnd = owner_hwnd_ ? owner_hwnd_() : nullptr;
    const std::string cur = zlaf::studio::trim_ascii(to_std(log_dir_edit_.GetData()));
    const std::string picked = pick_folder_dialog(
        hwnd,
        "Select local benchmark log output folder",
        cur.empty() ? default_benchmark_log_dir(settings_) : cur
    );
    if (!picked.empty()) {
        log_dir_edit_.SetData(to_upp(picked));
        if (settings_) {
            settings_->set_string("benchmark/log_dir", picked);
            settings_->save();
        }
    }
}

void UppEncoderBenchmarkPanel::run_benchmark() {
    if (!player_ || player_->has_job("encoder_benchmark")) return;
    const std::string src_path = zlaf::studio::trim_ascii(to_std(src_edit_.GetData()));
    const std::string log_dir = zlaf::studio::trim_ascii(to_std(log_dir_edit_.GetData()));
    if (settings_) {
        settings_->set_string("benchmark/log_dir", log_dir);
        settings_->save();
    }
    const std::string backend = selected_backend_ ? selected_backend_() : std::string(ZLAF_BACKEND_V6_STANDARD);
    const std::string profile = selected_classic_profile_ ? selected_classic_profile_() : std::string("Fast");

    auto result_box = std::make_shared<zlaf_benchmark_result_t>();
    auto report_box = std::make_shared<std::string>();
    auto saved_txt_box = std::make_shared<std::string>();

    score_lbl_.SetLabel("Running local encoder benchmark...");
    player_->run_job(
        "encoder_benchmark",
        [src_path, log_dir, backend, profile, result_box, report_box, saved_txt_box](
            zlaf::studio::CancellationToken &cancel,
            const std::function<void(const std::string &)> &progress,
            std::string &err_out
        ) {
            BenchProgressCtx pctx{&progress};
            const int rc = zlaf_run_encoder_benchmark(
                src_path.empty() ? nullptr : src_path.c_str(),
                backend.c_str(),
                profile.c_str(),
                30.0,
                &cancel.c_flag,
                &bench_progress_trampoline,
                &pctx,
                result_box.get()
            );
            if (cancel.is_cancelled() || rc == ZLAF_ERR_CANCELLED) {
                err_out = "Benchmark cancelled.";
                return;
            }
            if (rc != ZLAF_OK || !result_box->passed) {
                err_out = result_box->error_message[0]
                              ? std::string(result_box->error_message)
                              : std::string(zlaf_status_message(rc));
                return;
            }

            char hdr[1024]{};
            std::snprintf(
                hdr,
                sizeof(hdr),
                "Score: %.2f / 10.00  |  Mode: %s (%s)\n"
                "Throughput: %.2f MiB/s (%.2fx real-time, %.3f s elapsed)\n"
                "Compression: %.3fx (%.2f%% space savings, %llu -> %llu bytes)\n"
                "SHA-256 Round-Trip Verified: %s (%s)\n"
                "Workers: %d effective / %d target (logical CPUs: %d)\n"
                "Source: %s\n\n%s\n\n%s",
                result_box->score,
                result_box->backend_label,
                result_box->backend_id,
                result_box->throughput_mib_s,
                result_box->realtime_factor,
                result_box->elapsed_sec,
                result_box->compression_ratio,
                result_box->space_savings_pct,
                static_cast<unsigned long long>(result_box->pcm_bytes),
                static_cast<unsigned long long>(result_box->output_bytes),
                result_box->lossless_verified ? "YES" : "NO",
                result_box->pcm_sha256,
                result_box->budget.effective_workers,
                result_box->budget.target_workers,
                result_box->budget.logical_cpus,
                result_box->input_source_label,
                result_box->disclosure,
                result_box->raw_log
            );
            *report_box = hdr;

            if (!log_dir.empty()) {
                std::error_code ec;
                const auto dir_p = zlaf::studio::u8_to_path(log_dir);
                std::filesystem::create_directories(dir_p, ec);
                if (!ec) {
                    const auto now_t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
                    std::tm tm_val{};
#ifdef _WIN32
                    localtime_s(&tm_val, &now_t);
#else
                    localtime_r(&now_t, &tm_val);
#endif
                    char stamp[64]{};
                    std::snprintf(
                        stamp,
                        sizeof(stamp),
                        "benchmark_%04d%02d%02d_%02d%02d%02d",
                        tm_val.tm_year + 1900,
                        tm_val.tm_mon + 1,
                        tm_val.tm_mday,
                        tm_val.tm_hour,
                        tm_val.tm_min,
                        tm_val.tm_sec
                    );
                    const auto txt_p = dir_p / (std::string(stamp) + ".txt");
                    const auto json_p = dir_p / (std::string(stamp) + ".json");
                    {
                        std::ofstream tf(txt_p, std::ios::binary);
                        if (tf) tf << *report_box;
                    }
                    {
                        zlaf::studio::JsonObject jobj;
                        jobj["version"] = std::string(zlaf::studio::kStudioVersion);
                        jobj["score"] = result_box->score;
                        jobj["throughput_mib_s"] = result_box->throughput_mib_s;
                        jobj["realtime_factor"] = result_box->realtime_factor;
                        jobj["compression_ratio"] = result_box->compression_ratio;
                        jobj["space_savings_pct"] = result_box->space_savings_pct;
                        jobj["elapsed_sec"] = result_box->elapsed_sec;
                        jobj["lossless_verified"] = (result_box->lossless_verified != 0);
                        jobj["pcm_sha256"] = std::string(result_box->pcm_sha256);
                        jobj["backend_id"] = std::string(result_box->backend_id);
                        jobj["backend_label"] = std::string(result_box->backend_label);
                        jobj["effective_workers"] = static_cast<int64_t>(result_box->budget.effective_workers);
                        std::ofstream jf(json_p, std::ios::binary);
                        if (jf) jf << zlaf::studio::serialize_json(zlaf::studio::JsonValue(std::move(jobj)), true);
                    }
                    *saved_txt_box = zlaf::studio::path_to_native_u8(txt_p);
                }
            }
        },
        [this, result_box, report_box, saved_txt_box]() {
            char sline[256]{};
            std::snprintf(
                sline,
                sizeof(sline),
                "Benchmark Score: %.2f / 10.00  |  %.2f MiB/s  |  %.2f%% savings  |  SHA-256 verified",
                result_box->score,
                result_box->throughput_mib_s,
                result_box->space_savings_pct
            );
            score_lbl_.SetLabel(sline);
            std::string full = *report_box;
            if (!saved_txt_box->empty()) {
                full += "\nSaved local report: " + *saved_txt_box;
            }
            report_view_.Set(to_upp(full));
            update_buttons();
        }
    );
    update_buttons();
}

void UppEncoderBenchmarkPanel::update_buttons() {
    const bool busy = player_ && player_->has_job("encoder_benchmark");
    run_btn_.Enable(!busy);
    cancel_btn_.Enable(busy);
    src_browse_btn_.Enable(!busy);
    src_clear_btn_.Enable(!busy);
    log_browse_btn_.Enable(!busy);
}

void UppEncoderBenchmarkPanel::apply_theme(const UppAeroPalette &pal) {
    set_palette(pal);
    title_lbl_.SetInk(pal.text_primary).SetFont(Upp::StdFont(11).Bold());
    note_lbl_.SetInk(pal.text_muted).SetFont(Upp::StdFont(10));
    src_lbl_.SetInk(pal.text_primary).SetFont(Upp::StdFont(10));
    log_lbl_.SetInk(pal.text_primary).SetFont(Upp::StdFont(10));
    score_lbl_.SetInk(pal.accent).SetFont(Upp::StdFont(11).Bold());
    const Upp::Image fld_ico = render_svg_icon_transparent(assets::kSvgFolder_cstr(), 13, pal.text_primary);
    src_browse_btn_.SetImage(fld_ico);
    log_browse_btn_.SetImage(fld_ico);
    src_clear_btn_.SetImage(render_svg_icon_transparent(assets::kSvgClose_cstr(), 13, pal.text_primary));
    run_btn_.SetImage(render_svg_icon_transparent(assets::kSvgBenchmark_cstr(), 14, pal.accent));
    cancel_btn_.SetImage(render_svg_icon_transparent(assets::kSvgClose_cstr(), 13, pal.text_primary));
    style_doc_edit(report_view_, pal, true);
}

void UppEncoderBenchmarkPanel::Layout() {
    const Upp::Size sz = GetSize();
    const int pad = 10;
    const int w = std::max(120, sz.cx - 2 * pad);
    int y = 8;
    title_lbl_.SetRect(pad, y, w, 18);
    y += 20;
    note_lbl_.SetRect(pad, y, w, 28);
    y += 32;

    const int lbl_w = 98;
    const int btn_w = 74;
    src_lbl_.SetRect(pad, y, lbl_w, 22);
    src_edit_.SetRect(pad + lbl_w, y, std::max(60, w - lbl_w - 2 * btn_w - 10), 22);
    src_browse_btn_.SetRect(sz.cx - pad - 2 * btn_w - 4, y, btn_w, 22);
    src_clear_btn_.SetRect(sz.cx - pad - btn_w, y, btn_w, 22);
    y += 26;

    log_lbl_.SetRect(pad, y, lbl_w, 22);
    log_dir_edit_.SetRect(pad + lbl_w, y, std::max(60, w - lbl_w - btn_w - 6), 22);
    log_browse_btn_.SetRect(sz.cx - pad - btn_w, y, btn_w, 22);
    y += 28;

    const int half_w = (w - 8) / 2;
    run_btn_.SetRect(pad, y, half_w, 24);
    cancel_btn_.SetRect(pad + half_w + 8, y, w - half_w - 8, 24);
    y += 28;

    score_lbl_.SetRect(pad, y, w, 18);
    y += 20;

    report_view_.SetRect(pad, y, w, std::max(48, sz.cy - y - 8));
}

/* =========================================================================
 * UppLicensesDialog
 * ========================================================================= */
UppLicensesDialog::UppLicensesDialog(const UppAeroPalette &pal, const Upp::Image &app_icon)
    : pal_(pal) {
    Title("7ZLAF Studio - Open-Source Licence Texts");
    Sizeable().Zoomable();
    SetMinSize(Upp::Size(540, 420));
    SetRect(0, 0, 720, 560);
    if (!app_icon.IsEmpty()) Icon(app_icon);

    docs_ = {
        {"MIT License (7ZLAF Studio)", std::string(assets::kLicenseMit_text())},
        {"Third-Party Notices (NOTICE)", std::string(assets::kLicenseNotice_text())},
        {"BSD 2-Clause License (Ultimate++ v2026.1, LZ4, xxHash + zlib/libpng)",
         std::string(assets::kLicenseUltimatePp_text())},
        {"BSD Zero Clause License / 0BSD (XZ Utils / liblzma 5.8.5)",
         std::string(assets::kLicenseLiblzma0Bsd_text())},
        {"MIT License (lfreist/hwinfo)", std::string(assets::kLicenseHwinfoMit_text())},
        {"BSD 3-Clause License (PCI ID Database)", std::string(assets::kLicensePciIdsBsd3_text())},
        {"MIT License (Icons from SVG Repo -- Orchid Line Interface Icons)",
         std::string(assets::kLicenseSvgRepoOrchidMit_text())},
    };

    header_lbl_.SetLabel("Select a bundled open-source component licence to inspect its complete verbatim text:");
    close_btn_.SetLabel("Close");

    for (size_t i = 0; i < docs_.size(); ++i) {
        selector_.Add(static_cast<int>(i), to_upp(docs_[i].title));
    }
    selector_.WhenAction = [this]() {
        const int idx = selector_.GetIndex();
        if (idx >= 0 && idx < static_cast<int>(docs_.size())) {
            text_view_.Set(to_upp(docs_[static_cast<size_t>(idx)].body));
        }
    };
    close_btn_.WhenAction = [this]() { Close(); };

    Add(header_lbl_);
    Add(selector_);
    Add(text_view_);
    Add(close_btn_);

    select_document(0);
    apply_theme(pal_);
}

void UppLicensesDialog::select_document(int idx) {
    if (idx < 0 || idx >= static_cast<int>(docs_.size())) return;
    selector_.SetIndex(idx);
    text_view_.Set(to_upp(docs_[static_cast<size_t>(idx)].body));
}

int UppLicensesDialog::find_document_containing(std::string_view needle) const {
    for (size_t i = 0; i < docs_.size(); ++i) {
        if (docs_[i].title.find(needle) != std::string::npos) {
            return static_cast<int>(i);
        }
    }
    for (size_t i = 0; i < docs_.size(); ++i) {
        if (docs_[i].body.find(needle) != std::string::npos) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

std::string UppLicensesDialog::current_document_title() const {
    const int idx = selector_.GetIndex();
    if (idx >= 0 && idx < static_cast<int>(docs_.size())) return docs_[static_cast<size_t>(idx)].title;
    return {};
}

std::string UppLicensesDialog::current_document_text() const {
    return to_std(text_view_.Get());
}

void UppLicensesDialog::apply_theme(const UppAeroPalette &pal) {
    pal_ = pal;
    header_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(11));
    style_doc_edit(text_view_, pal_, true);
    Refresh();
}

void UppLicensesDialog::Paint(Upp::Draw &w) {
    w.DrawRect(GetSize(), pal_.dialog_bg);
}

void UppLicensesDialog::Layout() {
    const Upp::Size sz = GetSize();
    const int pad = 14;
    const int w = std::max(100, sz.cx - 2 * pad);
    header_lbl_.SetRect(pad, 12, w, 20);
    selector_.SetRect(pad, 36, w, 26);
    text_view_.SetRect(pad, 70, w, std::max(80, sz.cy - 118));
    close_btn_.SetRect(sz.cx - pad - 96, sz.cy - 38, 96, 26);
}

/* =========================================================================
 * UppChangelogDialog
 * ========================================================================= */
UppChangelogDialog::UppChangelogDialog(const UppAeroPalette &pal, const Upp::Image &app_icon)
    : pal_(pal) {
    Title("7ZLAF Studio - Full Master Change Log (Offline)");
    Sizeable().Zoomable();
    SetMinSize(Upp::Size(560, 440));
    SetRect(0, 0, 760, 600);
    if (!app_icon.IsEmpty()) Icon(app_icon);

    title_lbl_.SetLabel(to_upp(std::string("7ZLAF Studio ") + zlaf::studio::kStudioVersion + " -- Master Change Log"));
    close_btn_.SetLabel("Close");
    close_btn_.WhenAction = [this]() { Close(); };

    text_view_.Set(to_upp(html_changelog_to_plain_text(assets::kAssetFullChangelogHtml_text())));

    Add(title_lbl_);
    Add(text_view_);
    Add(close_btn_);
    apply_theme(pal_);
}

void UppChangelogDialog::apply_theme(const UppAeroPalette &pal) {
    pal_ = pal;
    title_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(13).Bold());
    style_doc_edit(text_view_, pal_, false);
    Refresh();
}

void UppChangelogDialog::Paint(Upp::Draw &w) {
    w.DrawRect(GetSize(), pal_.dialog_bg);
}

void UppChangelogDialog::Layout() {
    const Upp::Size sz = GetSize();
    const int pad = 14;
    const int w = std::max(100, sz.cx - 2 * pad);
    title_lbl_.SetRect(pad, 12, w, 24);
    text_view_.SetRect(pad, 42, w, std::max(100, sz.cy - 90));
    close_btn_.SetRect(sz.cx - pad - 96, sz.cy - 38, 96, 26);
}

/* =========================================================================
 * UppAboutDialog
 * ========================================================================= */
UppAboutDialog::UppAboutDialog(
    const UppAeroPalette &pal,
    const Upp::Image &app_icon,
    std::function<void()> on_open_licenses,
    std::function<void()> on_open_changelog
)
    : pal_(pal)
    , license_summary_(windows_upp_license_summary())
    , on_open_licenses_(std::move(on_open_licenses))
    , on_open_changelog_(std::move(on_open_changelog)) {
    Title("About 7ZLAF Studio");
    Sizeable().Zoomable();
    SetMinSize(Upp::Size(580, 520));
    SetRect(0, 0, 680, 620);
    if (!app_icon.IsEmpty()) {
        Icon(app_icon);
        logo_.set_image(app_icon);
    }

    title_lbl_.SetLabel(to_upp(std::string("7ZLAF Studio ") + zlaf::studio::kStudioVersion));
    runtime_lbl_.SetLabel(to_upp(
        std::string("Native C11/C++23 Desktop Build  |  Ultimate++ v2026.1  |  liblzma ") +
        (zlaf_lzma_version_string() ? zlaf_lzma_version_string() : "5.8.5") +
        "  |  " + zlaf::studio::platform::windows_os_display_label()
    ));

    license_hdr_.SetText("Open-Source Licensing Disclosure");
    license_lbl_.SetText(to_upp(license_summary_));
    license_card_.Add(license_hdr_);
    license_card_.Add(license_lbl_);

    ai_hdr_.SetText("AI Development Assistance Disclosure");
    ai_view_.Set(to_upp(zlaf::studio::kStudioAboutAiDisclosure));

    changes_hdr_.SetText("Release Highlights & History");
    changes_view_.Set(to_upp(zlaf::studio::kStudioPreviewChanges));

    licenses_btn_.SetLabel("Open-source licence texts...");
    changelog_btn_.SetLabel("Full master change log...");
    close_btn_.SetLabel("Close");

    licenses_btn_.WhenAction = [this]() {
        if (on_open_licenses_) on_open_licenses_();
    };
    changelog_btn_.WhenAction = [this]() {
        if (on_open_changelog_) on_open_changelog_();
    };
    close_btn_.WhenAction = [this]() { Close(); };

    Add(logo_);
    Add(title_lbl_);
    Add(runtime_lbl_);
    Add(license_card_);
    Add(ai_hdr_);
    Add(ai_view_);
    Add(changes_hdr_);
    Add(changes_view_);
    Add(licenses_btn_);
    Add(changelog_btn_);
    Add(close_btn_);

    apply_theme(pal_);
}

void UppAboutDialog::apply_theme(const UppAeroPalette &pal) {
    pal_ = pal;
    license_card_.set_palette(pal_);
    title_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(16).Bold());
    runtime_lbl_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(11));
    license_hdr_.SetInk(pal_.accent).SetFont(Upp::StdFont(11).Bold());
    license_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(10));
    ai_hdr_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(11).Bold());
    changes_hdr_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(11).Bold());
    style_doc_edit(ai_view_, pal_, false);
    style_doc_edit(changes_view_, pal_, false);
    Refresh();
}

void UppAboutDialog::Paint(Upp::Draw &w) {
    w.DrawRect(GetSize(), pal_.dialog_bg);
}

void UppAboutDialog::Layout() {
    const Upp::Size sz = GetSize();
    const int pad = 14;
    const int w = std::max(140, sz.cx - 2 * pad);

    logo_.SetRect(pad, 12, 42, 42);
    title_lbl_.SetRect(pad + 52, 12, w - 52, 24);
    runtime_lbl_.SetRect(pad + 52, 36, w - 52, 18);

    license_card_.SetRect(pad, 64, w, 128);
    license_hdr_.SetRect(10, 8, w - 20, 18);
    license_lbl_.SetRect(10, 26, w - 20, 96);

    ai_hdr_.SetRect(pad, 200, w, 18);
    ai_view_.SetRect(pad, 220, w, 92);

    changes_hdr_.SetRect(pad, 320, w, 18);
    const int footer_y = sz.cy - 40;
    changes_view_.SetRect(pad, 340, w, std::max(80, footer_y - 350));

    licenses_btn_.SetRect(pad, footer_y, 196, 26);
    changelog_btn_.SetRect(pad + 204, footer_y, 184, 26);
    close_btn_.SetRect(sz.cx - pad - 96, footer_y, 96, 26);
}

/* =========================================================================
 * UppSettingsDialog
 * ========================================================================= */
UppSettingsDialog::UppSettingsDialog(
    zlaf::studio::PlayerController *player,
    zlaf::studio::SettingsStore *settings,
    const Upp::Image &app_icon,
    bool disable_glass_cli,
    Callbacks callbacks
)
    : player_(player)
    , settings_(settings)
    , disable_glass_cli_(disable_glass_cli)
    , callbacks_(std::move(callbacks))
    , opacity_slider_(false)
    , shafts_slider_(false)
    , blur_slider_(false)
    , edge_slider_(false)
    , output_panel_(
          player,
          settings,
          [this](const char *k) { return get_toggle(k); },
          [this]() {
              if (callbacks_.on_toggle_changed) callbacks_.on_toggle_changed("output_routing", true);
          }
      )
    , benchmark_panel_(
          player,
          settings,
          [this]() -> void * { return native_window_handle(*this); },
          [this]() { return selected_encoder_backend(); },
          []() { return std::string("Fast"); }
      ) {
    Title("7ZLAF Studio - Settings");
    Sizeable().Zoomable();
    SetMinSize(Upp::Size(620, 580));
    SetRect(0, 0, 680, 660);
    if (!app_icon.IsEmpty()) Icon(app_icon);

    version_lbl_.SetLabel(to_upp(zlaf::studio::kStudioVersion));
    runtime_lbl_.SetLabel(to_upp(
        "Ultimate++ v2026.1 | " + zlaf::studio::platform::windows_os_display_label() +
        " | Display backend: " + display_backend_summary_label()
    ));
    hint_lbl_.SetText(
        "Settings persist locally across sessions. Bit-perfect hardware output requires exclusive WASAPI "
        "(or direct ALSA hw access on Linux); direct CD DSP bypass alone still routes through the OS mixer when shared output is selected."
    );
    Add(version_lbl_);
    Add(runtime_lbl_);
    Add(hint_lbl_);

    static constexpr std::array<const char *, 8> kTabNames = {
        "Appearance", "Playback", "CD ripper", "Conversion",
        "Batch converter", "Metadata", "Diagnostics", "System info"
    };
    for (int i = 0; i < 8; ++i) {
        tab_btns_[static_cast<size_t>(i)].SetLabel(kTabNames[static_cast<size_t>(i)]);
        tab_btns_[static_cast<size_t>(i)].WhenAction = [this, i]() { set_current_tab(i); };
        Add(tab_btns_[static_cast<size_t>(i)]);
        Add(tab_pages_[static_cast<size_t>(i)]);
    }

    /* Tab 0: Appearance */
    auto &p0 = tab_pages_[0];
    theme_lbl_.SetLabel("Color theme");
    theme_combo_.Add("system", "Use system setting");
    theme_combo_.Add("dark", "Dark");
    theme_combo_.Add("light", "Light");
    mica_chk_.SetLabel("Windows Mica window frame");
    mica_note_.SetText(
        zlaf::studio::platform::windows_mica_supported()
            ? "Mica is requested for the window frame. Page backgrounds remain simulated; Windows may use a solid fallback."
            : "Windows 11 Build 22000+ is required for DWM Mica; solid Aero frame fallback is active."
    );
    alpha_chk_.SetLabel("Transparent window (Aero alpha)");
    opacity_slider_.SetRange(60, 100);
    opacity_note_.SetLabel("Applies to the entire window, including controls; may interfere with Mica.");
    shafts_chk_.SetLabel("Windows 7-inspired light shafts");
    shafts_slider_.SetRange(0, 100);
    blur_slider_.SetRange(0, 20);
    edge_slider_.SetRange(0, 100);

    p0.Add(theme_lbl_);
    p0.Add(theme_combo_);
    p0.Add(mica_chk_);
    p0.Add(mica_note_);
    p0.Add(alpha_chk_);
    p0.Add(opacity_lbl_);
    p0.Add(opacity_slider_);
    p0.Add(opacity_note_);
    p0.Add(shafts_chk_);
    p0.Add(shafts_lbl_);
    p0.Add(shafts_slider_);
    p0.Add(blur_lbl_);
    p0.Add(blur_slider_);
    p0.Add(edge_lbl_);
    p0.Add(edge_slider_);

    auto on_appear = [this]() {
        if (loading_store_) return;
        if (settings_) {
            settings_->set_string("appearance/theme", to_std(theme_combo_.GetData()));
            settings_->set_bool("appearance/windows_mica", mica_chk_.Get() != 0);
            settings_->set_bool("appearance/window_transparency", alpha_chk_.Get() != 0);
            settings_->set_int("appearance/window_opacity", opacity_slider_.value());
            settings_->set_bool("appearance/aero_light_shafts", shafts_chk_.Get() != 0);
            settings_->set_int("appearance/light_shaft_strength", shafts_slider_.value());
            settings_->set_int("appearance/glass_blur_px", blur_slider_.value());
            settings_->set_int("appearance/edge_refraction", edge_slider_.value());
            settings_->save();
        }
        sync_appearance_labels();
        if (callbacks_.on_appearance_changed) callbacks_.on_appearance_changed();
    };
    theme_combo_.WhenAction = on_appear;
    mica_chk_.WhenAction = on_appear;
    alpha_chk_.WhenAction = on_appear;
    opacity_slider_.WhenAction = on_appear;
    shafts_chk_.WhenAction = on_appear;
    shafts_slider_.WhenAction = on_appear;
    blur_slider_.WhenAction = on_appear;
    edge_slider_.WhenAction = on_appear;

    /* Tab 1: Playback */
    tab_pages_[1].Add(output_panel_);

    /* Tab 2: CD ripper */
    cd_online_meta_chk_.SetLabel("Automatically look up CD metadata and album art online");
    cd_online_meta_chk_.Tip("Query MusicBrainz DiscID and Cover Art Archive automatically when an audio CD is scanned.");
    cd_online_meta_chk_.WhenAction = [this]() {
        if (loading_store_) return;
        const bool on = cd_online_meta_chk_.Get() != 0;
        if (settings_) {
            settings_->set_bool("cd/auto_online_metadata", on);
            settings_->save();
        }
        if (callbacks_.on_cd_online_meta_changed) callbacks_.on_cd_online_meta_changed(on);
    };
    tab_pages_[2].Add(cd_online_meta_chk_);

    /* Tab 3: Conversion */
    encoder_mode_lbl_.SetLabel("Encoder mode (.7ZLAF V6 parallel & classic presets):");
    for (const auto &spec : zlaf::studio::encoder_backend_specs()) {
        encoder_mode_combo_.Add(to_upp(spec.id), to_upp(spec.label));
    }
    encoder_mode_combo_.WhenAction = [this]() {
        if (loading_store_) return;
        if (settings_) {
            settings_->set_string("conversion/encoder_backend", selected_encoder_backend());
            settings_->save();
        }
        update_encoder_budget_label();
        if (callbacks_.on_encoder_backend_changed) callbacks_.on_encoder_backend_changed();
    };
    tab_pages_[3].Add(encoder_mode_lbl_);
    tab_pages_[3].Add(encoder_mode_combo_);
    tab_pages_[3].Add(encoder_budget_lbl_);
    tab_pages_[3].Add(benchmark_panel_);

    /* Tab 6: Diagnostics */
    diag_clear_btn_.SetLabel("Clear diagnostics log");
    diag_export_btn_.SetLabel("Export log now");
    diag_export_lbl_.SetLabel("Export target: ZLAF Logs");
    diag_session_hdr_.SetLabel("Session diagnostics log:");
    diag_encoder_hdr_.SetLabel("Live V6 encoder telemetry (25 Hz ring buffer):");
    diag_clear_btn_.WhenAction = [this]() { trigger_clear_diagnostics(); };
    diag_export_btn_.WhenAction = [this]() {
        if (callbacks_.on_export_diagnostics_now) {
            const std::string p = callbacks_.on_export_diagnostics_now();
            if (!p.empty()) {
                set_plain_label(diag_export_lbl_, "Saved diagnostics log: " + p);
            }
        }
    };
    tab_pages_[6].Add(diag_clear_btn_);
    tab_pages_[6].Add(diag_export_btn_);
    tab_pages_[6].Add(diag_export_lbl_);
    tab_pages_[6].Add(diag_session_hdr_);
    tab_pages_[6].Add(diag_session_view_);
    tab_pages_[6].Add(diag_encoder_hdr_);
    tab_pages_[6].Add(diag_encoder_view_);

    /* Tab 7: System info */
    sysinfo_detect_btn_.SetLabel("Detect / refresh system info");
    sysinfo_copy_btn_.SetLabel("Copy report");
    sysinfo_status_lbl_.SetLabel("Not queried on startup (click Detect to run bundled lfreist/hwinfo + CPUID inventory).");
    sysinfo_view_.Set(Upp::String(
        "Not queried yet.\n"
        "Click 'Detect / refresh system info' above to query CPU, ISA (AVX2/AVX-512/NEON), RAM, OS, and GPU inventory."
    ));
    sysinfo_detect_btn_.WhenAction = [this]() { refresh_system_info(); };
    sysinfo_copy_btn_.WhenAction = [this]() {
        Upp::WriteClipboardText(sysinfo_view_.Get());
        sysinfo_status_lbl_.SetLabel("Copied system hardware inventory report to clipboard.");
    };
    tab_pages_[7].Add(sysinfo_detect_btn_);
    tab_pages_[7].Add(sysinfo_copy_btn_);
    tab_pages_[7].Add(sysinfo_status_lbl_);
    tab_pages_[7].Add(sysinfo_view_);

    /* All 31 legacy toggles */
    toggles_.reserve(zlaf::studio::kStudioLegacyToggles.size());
    for (const auto &spec : zlaf::studio::kStudioLegacyToggles) {
        ToggleBinding b;
        b.tab_index = category_to_tab_index(spec.category);
        b.key = spec.key;
        b.default_val = spec.default_val;
        b.ctrl = std::make_unique<Upp::Option>();
        b.ctrl->SetLabel(spec.label);
        if (spec.tooltip && spec.tooltip[0]) b.ctrl->Tip(spec.tooltip);
        const std::string key_copy = b.key;
        Upp::Option *raw_opt = b.ctrl.get();
        raw_opt->WhenAction = [this, key_copy, raw_opt]() {
            if (loading_store_) return;
            const bool val = raw_opt->Get() != 0;
            if (settings_) {
                settings_->set_bool("placeholders/" + key_copy, val);
                settings_->save();
            }
            if (key_copy == "exclusive_var" || key_copy == "cd_use_c2_var" || key_copy == "cd_bitperfect_var") {
                output_panel_.sync_to_player();
            }
            if (key_copy == "aero_theme_var" || key_copy == "aero_art_bg_var" || key_copy == "aero_fx_var") {
                if (callbacks_.on_appearance_changed) callbacks_.on_appearance_changed();
            }
            if (callbacks_.on_toggle_changed) callbacks_.on_toggle_changed(key_copy, val);
        };
        tab_pages_[static_cast<size_t>(b.tab_index)].Add(*b.ctrl);
        toggles_.push_back(std::move(b));
    }

    /* Footer */
    about_btn_.SetLabel("About 7ZLAF Studio");
    reset_btn_.SetLabel("Reset all settings...");
    close_btn_.SetLabel("Close");
    about_btn_.WhenAction = [this]() {
        if (callbacks_.on_open_about) callbacks_.on_open_about();
    };
    reset_btn_.WhenAction = [this]() {
        if (Upp::PromptYesNo("Reset all 7ZLAF Studio settings back to factory defaults?")) {
            if (callbacks_.on_reset_settings) callbacks_.on_reset_settings();
        }
    };
    close_btn_.WhenAction = [this]() { Close(); };
    Add(about_btn_);
    Add(reset_btn_);
    Add(close_btn_);

    reload_from_store();
    set_current_tab(0);
}

void UppSettingsDialog::reload_from_store() {
    loading_store_ = true;
    const std::string theme = settings_ ? settings_->get_string("appearance/theme", "system") : "system";
    theme_combo_.SetData(to_upp((theme == "dark" || theme == "light") ? theme : "system"));

    const bool mica_default = zlaf::studio::platform::windows_mica_supported();
    mica_chk_.Set(settings_ ? (settings_->get_bool("appearance/windows_mica", mica_default) ? 1 : 0) : (mica_default ? 1 : 0));
    mica_chk_.Enable(mica_default && !disable_glass_cli_);

    alpha_chk_.Set(settings_ ? (settings_->get_bool("appearance/window_transparency", false) ? 1 : 0) : 0);
    alpha_chk_.Enable(!disable_glass_cli_);
    opacity_slider_.SetValueQuiet(settings_ ? std::clamp(settings_->get_int("appearance/window_opacity", 94), 60, 100) : 94);

    shafts_chk_.Set(settings_ ? (settings_->get_bool("appearance/aero_light_shafts", true) ? 1 : 0) : 1);
    shafts_slider_.SetValueQuiet(settings_ ? std::clamp(settings_->get_int("appearance/light_shaft_strength", 55), 0, 100) : 55);
    blur_slider_.SetValueQuiet(settings_ ? std::clamp(settings_->get_int("appearance/glass_blur_px", 8), 0, 20) : 8);
    edge_slider_.SetValueQuiet(settings_ ? std::clamp(settings_->get_int("appearance/edge_refraction", 60), 0, 100) : 60);

    cd_online_meta_chk_.Set(settings_ ? (settings_->get_bool("cd/auto_online_metadata", true) ? 1 : 0) : 1);

    const std::string raw_backend = settings_ ? settings_->get_string("conversion/encoder_backend", ZLAF_BACKEND_V6_STANDARD)
                                              : std::string(ZLAF_BACKEND_V6_STANDARD);
    const std::string norm_backend = zlaf::studio::normalize_encoder_backend_id(raw_backend);
    encoder_mode_combo_.SetData(to_upp(norm_backend));

    for (auto &b : toggles_) {
        const bool v = settings_ ? settings_->get_bool("placeholders/" + b.key, b.default_val) : b.default_val;
        b.ctrl->Set(v ? 1 : 0);
    }
    loading_store_ = false;

    sync_appearance_labels();
    update_encoder_budget_label();
    output_panel_.refresh_devices_now();
    output_panel_.sync_to_player();
}

void UppSettingsDialog::sync_appearance_labels() {
    opacity_lbl_.SetLabel(to_upp("Window opacity: " + std::to_string(opacity_slider_.value()) + "%"));
    shafts_lbl_.SetLabel(to_upp("Light shaft intensity: " + std::to_string(shafts_slider_.value()) + "%"));
    blur_lbl_.SetLabel(to_upp("Simulated background blur: " + std::to_string(blur_slider_.value()) + " px"));
    edge_lbl_.SetLabel(to_upp("Simulated edge refraction: " + std::to_string(edge_slider_.value()) + "%"));
    opacity_slider_.Enable(!disable_glass_cli_);
}

void UppSettingsDialog::update_encoder_budget_label() {
    encoder_budget_lbl_.SetText(to_upp(zlaf::studio::format_encoder_budget_notice(selected_encoder_backend())));
}

void UppSettingsDialog::set_current_tab(int index) {
    current_tab_ = std::clamp(index, 0, 7);
    for (int i = 0; i < 8; ++i) {
        tab_pages_[static_cast<size_t>(i)].Show(i == current_tab_);
        tab_btns_[static_cast<size_t>(i)].SetFont(
            (i == current_tab_) ? Upp::StdFont(11).Bold() : Upp::StdFont(11)
        );
    }
    Layout();
    Refresh();
}

bool UppSettingsDialog::get_toggle(std::string_view key) const {
    for (const auto &b : toggles_) {
        if (b.key == key) return b.ctrl->Get() != 0;
    }
    return false;
}

void UppSettingsDialog::set_toggle(std::string_view key, bool val, bool fire_callback) {
    for (auto &b : toggles_) {
        if (b.key == key) {
            const bool prev_load = loading_store_;
            loading_store_ = !fire_callback;
            b.ctrl->Set(val ? 1 : 0);
            loading_store_ = prev_load;
            if (settings_) {
                settings_->set_bool("placeholders/" + b.key, val);
                settings_->save();
            }
            if (fire_callback) {
                if (b.key == "exclusive_var" || b.key == "cd_use_c2_var" || b.key == "cd_bitperfect_var") {
                    output_panel_.sync_to_player();
                }
                if (b.key == "aero_theme_var" || b.key == "aero_art_bg_var" || b.key == "aero_fx_var") {
                    if (callbacks_.on_appearance_changed) callbacks_.on_appearance_changed();
                }
                if (callbacks_.on_toggle_changed) callbacks_.on_toggle_changed(b.key, val);
            }
            return;
        }
    }
}

Upp::Option *UppSettingsDialog::find_toggle_option(std::string_view key) {
    for (auto &b : toggles_) {
        if (b.key == key) return b.ctrl.get();
    }
    return nullptr;
}

bool UppSettingsDialog::cd_auto_online_metadata() const {
    return cd_online_meta_chk_.Get() != 0;
}

std::string UppSettingsDialog::selected_encoder_backend() const {
    const std::string raw = to_std(encoder_mode_combo_.GetData());
    return zlaf::studio::normalize_encoder_backend_id(raw.empty() ? ZLAF_BACKEND_V6_STANDARD : raw);
}

void UppSettingsDialog::refresh_system_info() {
    if (!player_ || player_->has_job("sysinfo")) return;
    sysinfo_status_lbl_.SetLabel("Collecting hardware inventory (lfreist/hwinfo + CPUID + OS telemetry)...");
    sysinfo_detect_btn_.Disable();
    auto report_box = std::make_shared<std::string>();
    player_->run_job(
        "sysinfo",
        [report_box](
            zlaf::studio::CancellationToken &,
            const std::function<void(const std::string &)> &,
            std::string &err_out
        ) {
            std::string buf(65536, '\0');
            const int rc = zlaf_collect_system_info(buf.data(), buf.size());
            if (rc != ZLAF_OK) {
                err_out = zlaf_status_message(rc);
                return;
            }
            buf.resize(std::strlen(buf.c_str()));
            *report_box = std::move(buf);
        },
        [this, report_box]() {
            sysinfo_view_.Set(to_upp(*report_box));
            sysinfo_status_lbl_.SetLabel("System hardware inventory updated.");
            sysinfo_detect_btn_.Enable();
        }
    );
}

void UppSettingsDialog::set_diagnostics_log_text(std::string_view session_log, std::string_view export_path) {
    if (!diag_session_view_.HasFocus()) {
        diag_session_view_.Set(to_upp(session_log));
    }
    if (!export_path.empty()) {
        set_plain_label(diag_export_lbl_, std::string("Log folder: ") + std::string(export_path));
    }
}

void UppSettingsDialog::set_encoder_telemetry_text(std::string_view enc_log) {
    if (!diag_encoder_view_.HasFocus()) {
        diag_encoder_view_.Set(to_upp(enc_log));
    }
}

void UppSettingsDialog::trigger_clear_diagnostics() {
    diag_session_view_.Clear();
    diag_encoder_view_.Clear();
    if (callbacks_.on_clear_diagnostics) callbacks_.on_clear_diagnostics();
}

void UppSettingsDialog::update_job_buttons() {
    benchmark_panel_.update_buttons();
    sysinfo_detect_btn_.Enable(!(player_ && player_->has_job("sysinfo")));
}

std::vector<Upp::Option *> UppSettingsDialog::all_checkboxes_on_tab(int tab_idx) {
    std::vector<Upp::Option *> out;
    if (tab_idx == 0) {
        out.push_back(&mica_chk_);
        out.push_back(&alpha_chk_);
        out.push_back(&shafts_chk_);
    } else if (tab_idx == 2) {
        out.push_back(&cd_online_meta_chk_);
    }
    for (auto &b : toggles_) {
        if (b.tab_index == tab_idx) out.push_back(b.ctrl.get());
    }
    return out;
}

std::vector<Upp::DropList *> UppSettingsDialog::all_combos_on_tab(int tab_idx) {
    std::vector<Upp::DropList *> out;
    if (tab_idx == 0) out.push_back(&theme_combo_);
    else if (tab_idx == 1) out.push_back(&output_panel_.device_combo());
    else if (tab_idx == 3) out.push_back(&encoder_mode_combo_);
    return out;
}

std::vector<AeroSliderCtrl *> UppSettingsDialog::all_sliders_on_tab(int tab_idx) {
    std::vector<AeroSliderCtrl *> out;
    if (tab_idx == 0) {
        out.push_back(&opacity_slider_);
        out.push_back(&shafts_slider_);
        out.push_back(&blur_slider_);
        out.push_back(&edge_slider_);
    }
    return out;
}

bool UppSettingsDialog::Key(Upp::dword key, int count) {
    if (key == (Upp::K_TAB | Upp::K_CTRL)) {
        set_current_tab((current_tab_ + 1) % 8);
        return true;
    }
    if (key == (Upp::K_TAB | Upp::K_CTRL | Upp::K_SHIFT)) {
        set_current_tab((current_tab_ + 7) % 8);
        return true;
    }
    if (key == Upp::K_ESCAPE) {
        Close();
        return true;
    }
    return Upp::TopWindow::Key(key, count);
}

void UppSettingsDialog::apply_theme(const UppAeroPalette &pal) {
    pal_ = pal;
    version_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(12).Bold());
    runtime_lbl_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(10));
    hint_lbl_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(10));

    for (auto &pg : tab_pages_) pg.set_palette(pal_);

    theme_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(11).Bold());
    mica_note_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(10));
    opacity_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(10));
    opacity_note_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(10));
    shafts_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(10));
    blur_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(10));
    edge_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(10));
    opacity_slider_.set_palette(pal_);
    shafts_slider_.set_palette(pal_);
    blur_slider_.set_palette(pal_);
    edge_slider_.set_palette(pal_);

    output_panel_.apply_theme(pal_);
    encoder_mode_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(11).Bold());
    encoder_budget_lbl_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(10));
    benchmark_panel_.apply_theme(pal_);

    diag_export_lbl_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(10));
    diag_session_hdr_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(10).Bold());
    diag_encoder_hdr_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(10).Bold());
    style_doc_edit(diag_session_view_, pal_, true);
    style_doc_edit(diag_encoder_view_, pal_, true);

    sysinfo_status_lbl_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(10));
    style_doc_edit(sysinfo_view_, pal_, true);
    diag_clear_btn_.SetImage(render_svg_icon_transparent(assets::kSvgTrash_cstr(), 13, pal_.text_primary));
    diag_export_btn_.SetImage(render_svg_icon_transparent(assets::kSvgSave_cstr(), 13, pal_.text_primary));
    sysinfo_detect_btn_.SetImage(render_svg_icon_transparent(assets::kSvgBenchmark_cstr(), 14, pal_.accent));
    about_btn_.SetImage(render_svg_icon_transparent(assets::kSvgInfo_cstr(), 14, pal_.text_primary));
    reset_btn_.SetImage(render_svg_icon_transparent(assets::kSvgRefresh_cstr(), 13, pal_.text_primary));
    Refresh();
}

void UppSettingsDialog::Paint(Upp::Draw &w) {
    w.DrawRect(GetSize(), pal_.dialog_bg);
}

void UppSettingsDialog::Layout() {
    const Upp::Size sz = GetSize();
    const int pad = 14;
    const int w = std::max(200, sz.cx - 2 * pad);

    version_lbl_.SetRect(pad, 10, w, 18);
    runtime_lbl_.SetRect(pad, 28, w, 16);
    hint_lbl_.SetRect(pad, 46, w, 30);

    /* 2x4 wrapping tab strip */
    const int cell_w = (w - 12) / 4;
    for (int i = 0; i < 8; ++i) {
        const int row = i / 4;
        const int col = i % 4;
        const int x = pad + col * (cell_w + 4);
        const int bw = (col == 3) ? (pad + w - x) : cell_w;
        tab_btns_[static_cast<size_t>(i)].SetRect(x, 80 + row * 28, bw, 25);
    }

    const int page_top = 142;
    const int footer_y = sz.cy - 38;
    const int page_h = std::max(180, footer_y - page_top - 10);
    for (int i = 0; i < 8; ++i) {
        tab_pages_[static_cast<size_t>(i)].SetRect(pad, page_top, w, page_h);
    }

    const int pw = std::max(140, w - 24);
    const int px = 12;

    /* Layout Tab 0: Appearance */
    {
        int y = 10;
        theme_lbl_.SetRect(px, y, pw, 18); y += 20;
        theme_combo_.SetRect(px, y, pw, 24); y += 30;
        mica_chk_.SetRect(px, y, pw, 20); y += 22;
        mica_note_.SetRect(px, y, pw, 28); y += 30;
        alpha_chk_.SetRect(px, y, pw, 20); y += 22;
        opacity_lbl_.SetRect(px, y, pw, 16); y += 18;
        opacity_slider_.SetRect(px, y, pw, 20); y += 22;
        opacity_note_.SetRect(px, y, pw, 18); y += 22;
        shafts_chk_.SetRect(px, y, pw, 20); y += 22;
        shafts_lbl_.SetRect(px, y, pw, 16); y += 18;
        shafts_slider_.SetRect(px, y, pw, 20); y += 24;
        blur_lbl_.SetRect(px, y, pw, 16); y += 18;
        blur_slider_.SetRect(px, y, pw, 20); y += 24;
        edge_lbl_.SetRect(px, y, pw, 16); y += 18;
        edge_slider_.SetRect(px, y, pw, 20); y += 26;
        for (auto &b : toggles_) {
            if (b.tab_index == 0) {
                b.ctrl->SetRect(px, y, pw, 20);
                y += 22;
            }
        }
    }

    /* Layout Tab 1: Playback */
    {
        output_panel_.SetRect(px, 10, pw, 96);
        int y = 116;
        for (auto &b : toggles_) {
            if (b.tab_index == 1) {
                b.ctrl->SetRect(px, y, pw, 22);
                y += 26;
            }
        }
    }

    /* Layout Tab 2: CD ripper */
    {
        int y = 12;
        cd_online_meta_chk_.SetRect(px, y, pw, 22);
        y += 28;
        for (auto &b : toggles_) {
            if (b.tab_index == 2) {
                b.ctrl->SetRect(px, y, pw, 22);
                y += 26;
            }
        }
    }

    /* Layout Tab 3: Conversion */
    {
        int y = 10;
        encoder_mode_lbl_.SetRect(px, y, pw, 18); y += 20;
        encoder_mode_combo_.SetRect(px, y, pw, 24); y += 28;
        encoder_budget_lbl_.SetRect(px, y, pw, 30); y += 34;
        for (auto &b : toggles_) {
            if (b.tab_index == 3) {
                b.ctrl->SetRect(px, y, pw, 20);
                y += 22;
            }
        }
        y += 4;
        benchmark_panel_.SetRect(px, y, pw, std::max(180, page_h - y - 10));
    }

    /* Layout Tab 4: Batch converter & Tab 5: Metadata */
    for (int t : {4, 5}) {
        int y = 14;
        for (auto &b : toggles_) {
            if (b.tab_index == t) {
                b.ctrl->SetRect(px, y, pw, 22);
                y += 28;
            }
        }
    }

    /* Layout Tab 6: Diagnostics */
    {
        int y = 10;
        for (auto &b : toggles_) {
            if (b.tab_index == 6) {
                b.ctrl->SetRect(px, y, pw, 20);
                y += 21;
            }
        }
        y += 4;
        diag_clear_btn_.SetRect(px, y, 160, 24);
        diag_export_btn_.SetRect(px + 168, y, 140, 24);
        diag_export_lbl_.SetRect(px + 316, y + 3, std::max(80, pw - 316), 18);
        y += 28;
        const int avail_h = std::max(100, page_h - y - 10);
        const int box_h = std::max(40, (avail_h - 40) / 2);
        diag_session_hdr_.SetRect(px, y, pw, 16); y += 18;
        diag_session_view_.SetRect(px, y, pw, box_h); y += box_h + 6;
        diag_encoder_hdr_.SetRect(px, y, pw, 16); y += 18;
        diag_encoder_view_.SetRect(px, y, pw, std::max(40, page_h - y - 10));
    }

    /* Layout Tab 7: System info */
    {
        sysinfo_detect_btn_.SetRect(px, 10, 200, 26);
        sysinfo_copy_btn_.SetRect(px + 208, 10, 120, 26);
        sysinfo_status_lbl_.SetRect(px, 40, pw, 18);
        sysinfo_view_.SetRect(px, 62, pw, std::max(100, page_h - 74));
    }

    about_btn_.SetRect(pad, footer_y, 148, 26);
    reset_btn_.SetRect(pad + 156, footer_y, 148, 26);
    close_btn_.SetRect(sz.cx - pad - 96, footer_y, 96, 26);
}

/* =========================================================================
 * UppMiniPlayerWindow (1:2 Portrait Mini Player)
 * ========================================================================= */
UppMiniPlayerWindow::UppMiniPlayerWindow(
    zlaf::studio::PlayerController *player,
    const Upp::Image &app_icon,
    std::function<void()> on_restore_main
)
    : player_(player)
    , on_restore_main_(std::move(on_restore_main))
    , stage_card_(true)
    , seek_slider_(false)
    , vol_slider_(false) {
    Title("7ZLAF Mini Player");
    Sizeable();
    SetMinSize(Upp::Size(240, 480));
    SetRect(0, 0, 320, 640);
    if (!app_icon.IsEmpty()) Icon(app_icon);

    seek_slider_.SetRange(0, 1000);
    vol_slider_.SetRange(0, 100);
    vol_lbl_.SetLabel("Vol");
    prev_btn_.SetLabel("");
    prev_btn_.Tip("Previous track");
    play_btn_.SetLabel("Play");
    stop_btn_.SetLabel("Stop");
    next_btn_.SetLabel("");
    next_btn_.Tip("Next track");
    shuffle_btn_.SetLabel("Shuffle: Off");
    loop_btn_.SetLabel("Loop: Off");
    expand_btn_.SetLabel("Full Studio window");

    Add(backdrop_.SizePos());
    backdrop_.Add(stage_card_);
    stage_card_.Add(art_ctrl_);
    stage_card_.Add(title_lbl_);
    stage_card_.Add(artist_lbl_);
    stage_card_.Add(format_lbl_);

    backdrop_.Add(seek_slider_);
    backdrop_.Add(time_lbl_);
    backdrop_.Add(prev_btn_);
    backdrop_.Add(play_btn_);
    backdrop_.Add(stop_btn_);
    backdrop_.Add(next_btn_);
    backdrop_.Add(shuffle_btn_);
    backdrop_.Add(loop_btn_);
    backdrop_.Add(vol_lbl_);
    backdrop_.Add(vol_slider_);
    backdrop_.Add(expand_btn_);

    prev_btn_.WhenAction = [this]() { if (player_) player_->skip(-1); };
    play_btn_.WhenAction = [this]() { if (player_) player_->toggle_play_pause(); };
    stop_btn_.WhenAction = [this]() { if (player_) player_->stop(); };
    next_btn_.WhenAction = [this]() { if (player_) player_->skip(1); };
    shuffle_btn_.WhenAction = [this]() { if (player_) player_->toggle_shuffle(); };
    loop_btn_.WhenAction = [this]() { if (player_) player_->cycle_loop_mode(); };
    seek_slider_.WhenAction = [this]() {
        if (syncing_ || !player_ || !player_->has_loaded_track()) return;
        const double dur = std::max(0.0, player_->duration_seconds());
        const int target = static_cast<int>(std::lround((seek_slider_.value() / 1000.0) * dur));
        player_->seek_seconds(target);
    };
    vol_slider_.WhenAction = [this]() {
        if (syncing_ || !player_) return;
        player_->set_volume_percent(vol_slider_.value());
    };
    expand_btn_.WhenAction = [this]() {
        Close();
        if (on_restore_main_) on_restore_main_();
    };

    refresh_transport();
}

void UppMiniPlayerWindow::sync_state(
    const UppAeroPalette &pal,
    const Upp::Image &art_img,
    const zlaf::studio::RgbaImageBuffer *art_rgba,
    bool art_bg_enabled,
    bool aero_fx_enabled,
    bool disable_glass,
    int shaft_strength,
    int blur_px,
    int edge_strength
) {
    pal_ = pal;
    backdrop_.configure(pal_, art_bg_enabled, aero_fx_enabled, disable_glass, shaft_strength, blur_px, edge_strength, art_rgba);
    stage_card_.set_palette(pal_);
    art_ctrl_.set_image(art_img);
    seek_slider_.set_palette(pal_);
    vol_slider_.set_palette(pal_);

    const Upp::Color stage_fg = pal_.high_contrast ? pal_.text_primary : Upp::Color(0xec, 0xf6, 0xfc);
    const Upp::Color stage_sub = pal_.high_contrast ? pal_.text_muted : Upp::Color(0xb2, 0xd4, 0xe8);
    title_lbl_.SetInk(stage_fg).SetFont(Upp::StdFont(14).Bold());
    artist_lbl_.SetInk(stage_sub).SetFont(Upp::StdFont(11));
    format_lbl_.SetInk(stage_sub).SetFont(Upp::StdFont(10));
    time_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(10));
    vol_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(10));
    prev_btn_.SetImage(render_svg_icon_transparent(assets::kSvgPrev_cstr(), 14, pal_.text_primary));
    stop_btn_.SetImage(render_svg_icon_transparent(assets::kSvgStop_cstr(), 13, pal_.text_primary));
    next_btn_.SetImage(render_svg_icon_transparent(assets::kSvgNext_cstr(), 14, pal_.text_primary));
    expand_btn_.SetImage(render_svg_icon_transparent(assets::kSvgActualSize_cstr(), 14, pal_.text_primary));
    refresh_transport();
}

void UppMiniPlayerWindow::refresh_transport() {
    if (!player_) return;
    syncing_ = true;
    if (player_->has_loaded_track()) {
        const auto &item = player_->current_item();
        const auto &meta = player_->current_meta();
        std::string t = meta.tag_value("title");
        if (t.empty()) t = item.display_name();
        std::string a = meta.tag_value("artist");
        const std::string al = meta.tag_value("album");
        if (!a.empty() && !al.empty()) a += " -- " + al;
        else if (a.empty()) a = al;
        set_plain_label(title_lbl_, t);
        set_plain_label(artist_lbl_, a.empty() ? "7ZLAF Studio" : a);
        const bool is_zlaf = !item.is_cd_track && zlaf::studio::ascii_iends_with(item.file_path, ".7zlaf");
        set_plain_label(format_lbl_, zlaf::studio::format_track_codec_line(meta, is_zlaf));
    } else {
        title_lbl_.SetText("No track loaded");
        artist_lbl_.SetText("Add audio files in Studio");
        format_lbl_.SetText("Ready");
    }

    const double dur = player_->has_loaded_track() ? std::max(0.0, player_->duration_seconds()) : 0.0;
    const double pos = player_->has_loaded_track() ? std::clamp(player_->position_seconds(), 0.0, dur) : 0.0;
    seek_slider_.Enable(dur > 0.0);
    seek_slider_.SetValueQuiet(dur > 0.0 ? static_cast<int>(std::lround((pos / dur) * 1000.0)) : 0);
    time_lbl_.SetLabel(to_upp(fmt_mm_ss(pos) + " / " + fmt_mm_ss(dur)));

    const bool active_play = player_->is_playing() && !player_->is_paused();
    play_btn_.SetLabel(active_play ? "Pause" : "Play");
    play_btn_.SetImage(render_svg_icon_transparent(
        active_play ? assets::kSvgPause_cstr() : assets::kSvgPlay_cstr(), 14, pal_.accent
    ));
    shuffle_btn_.SetLabel(player_->shuffle_enabled() ? "Shuffle: On" : "Shuffle: Off");
    shuffle_btn_.SetImage(render_svg_icon_transparent(
        assets::kSvgShuffle_cstr(), 14, player_->shuffle_enabled() ? pal_.accent : pal_.text_primary
    ));
    const std::string lm = player_->loop_mode();
    loop_btn_.SetLabel(lm == "one" ? "Loop: One" : (lm == "all" ? "Loop: All" : "Loop: Off"));
    loop_btn_.SetImage(render_svg_icon_transparent(
        assets::kSvgLoop_cstr(), 14, (lm != "off") ? pal_.accent : pal_.text_primary
    ));

    const bool vol_bypass = player_->exclusive_enabled() ||
                            (player_->has_loaded_track() && player_->current_item().is_cd_track && player_->cd_dsp_bypass());
    vol_slider_.Enable(!vol_bypass);
    vol_slider_.SetValueQuiet(player_->volume_percent());
    syncing_ = false;
}

bool UppMiniPlayerWindow::Key(Upp::dword key, int count) {
    if (key == Upp::K_SPACE) {
        if (player_) player_->toggle_play_pause();
        return true;
    }
    if (key == Upp::K_ESCAPE) {
        Close();
        return true;
    }
    return Upp::TopWindow::Key(key, count);
}

void UppMiniPlayerWindow::Layout() {
    const Upp::Size sz = GetSize();
    const int pad = 12;
    const int w = std::max(200, sz.cx - 2 * pad);

    const int stage_h = std::max(240, sz.cy - 210);
    stage_card_.SetRect(pad, pad, w, stage_h);
    const int art_s = std::clamp(std::min(w - 28, stage_h - 86), 96, 260);
    art_ctrl_.SetRect((w - art_s) / 2, 12, art_s, art_s);
    title_lbl_.SetRect(10, 18 + art_s, w - 20, 22);
    artist_lbl_.SetRect(10, 40 + art_s, w - 20, 18);
    format_lbl_.SetRect(10, 60 + art_s, w - 20, 18);

    int y = pad + stage_h + 10;
    seek_slider_.SetRect(pad, y, w, 20); y += 20;
    time_lbl_.SetRect(pad, y, w, 16); y += 22;

    const int bw = (w - 18) / 4;
    prev_btn_.SetRect(pad, y, bw, 28);
    play_btn_.SetRect(pad + bw + 6, y, bw, 28);
    stop_btn_.SetRect(pad + 2 * (bw + 6), y, bw, 28);
    next_btn_.SetRect(pad + 3 * (bw + 6), y, w - 3 * (bw + 6), 28);
    y += 34;

    const int hw = (w - 6) / 2;
    shuffle_btn_.SetRect(pad, y, hw, 24);
    loop_btn_.SetRect(pad + hw + 6, y, w - hw - 6, 24);
    y += 30;

    vol_lbl_.SetRect(pad, y, 30, 20);
    vol_slider_.SetRect(pad + 32, y, w - 32, 20);
    y += 26;

    expand_btn_.SetRect(pad, std::min(y, sz.cy - 34), w, 26);
}

/* =========================================================================
 * UppFullScreenWindow
 * ========================================================================= */
UppFullScreenWindow::UppFullScreenWindow(
    zlaf::studio::PlayerController *player,
    const Upp::Image &app_icon,
    std::function<void()> on_exit_fullscreen
)
    : player_(player)
    , on_exit_fullscreen_(std::move(on_exit_fullscreen))
    , stage_card_(true)
    , transport_card_(false)
    , seek_slider_(false)
    , vol_slider_(false) {
    Title("7ZLAF Studio - Full Screen");
    FrameLess();
    SetRect(0, 0, 1366, 768);
    if (!app_icon.IsEmpty()) Icon(app_icon);

    seek_slider_.SetRange(0, 1000);
    vol_slider_.SetRange(0, 100);
    shuffle_btn_.SetLabel("Shuffle: Off");
    prev_btn_.SetLabel("");
    prev_btn_.Tip("Previous track");
    play_btn_.SetLabel("Play");
    stop_btn_.SetLabel("Stop");
    next_btn_.SetLabel("");
    next_btn_.Tip("Next track");
    loop_btn_.SetLabel("Loop: Off");
    vol_lbl_.SetLabel("Volume");
    exit_btn_.SetLabel("Exit full screen (Esc)");

    Add(backdrop_.SizePos());
    backdrop_.Add(stage_card_);
    stage_card_.Add(art_ctrl_);
    stage_card_.Add(title_lbl_);
    stage_card_.Add(artist_lbl_);
    stage_card_.Add(format_lbl_);
    stage_card_.Add(metrics_lbl_);
    stage_card_.Add(spectrum_);

    backdrop_.Add(transport_card_);
    transport_card_.Add(seek_slider_);
    transport_card_.Add(time_lbl_);
    transport_card_.Add(shuffle_btn_);
    transport_card_.Add(prev_btn_);
    transport_card_.Add(play_btn_);
    transport_card_.Add(stop_btn_);
    transport_card_.Add(next_btn_);
    transport_card_.Add(loop_btn_);
    transport_card_.Add(vol_lbl_);
    transport_card_.Add(vol_slider_);
    transport_card_.Add(exit_btn_);

    prev_btn_.WhenAction = [this]() { if (player_) player_->skip(-1); };
    play_btn_.WhenAction = [this]() { if (player_) player_->toggle_play_pause(); };
    stop_btn_.WhenAction = [this]() { if (player_) player_->stop(); };
    next_btn_.WhenAction = [this]() { if (player_) player_->skip(1); };
    shuffle_btn_.WhenAction = [this]() { if (player_) player_->toggle_shuffle(); };
    loop_btn_.WhenAction = [this]() { if (player_) player_->cycle_loop_mode(); };
    seek_slider_.WhenAction = [this]() {
        if (syncing_ || !player_ || !player_->has_loaded_track()) return;
        const double dur = std::max(0.0, player_->duration_seconds());
        player_->seek_seconds(static_cast<int>(std::lround((seek_slider_.value() / 1000.0) * dur)));
    };
    vol_slider_.WhenAction = [this]() {
        if (syncing_ || !player_) return;
        player_->set_volume_percent(vol_slider_.value());
    };
    exit_btn_.WhenAction = [this]() {
        Close();
        if (on_exit_fullscreen_) on_exit_fullscreen_();
    };
    refresh_transport();
}

void UppFullScreenWindow::sync_state(
    const UppAeroPalette &pal,
    const Upp::Image &art_img,
    const zlaf::studio::RgbaImageBuffer *art_rgba,
    bool art_bg_enabled,
    bool aero_fx_enabled,
    bool disable_glass,
    int shaft_strength,
    int blur_px,
    int edge_strength
) {
    pal_ = pal;
    backdrop_.configure(pal_, art_bg_enabled, aero_fx_enabled, disable_glass, shaft_strength, blur_px, edge_strength, art_rgba);
    stage_card_.set_palette(pal_);
    transport_card_.set_palette(pal_);
    art_ctrl_.set_image(art_img);
    seek_slider_.set_palette(pal_);
    vol_slider_.set_palette(pal_);

    const Upp::Color stage_fg = pal_.high_contrast ? pal_.text_primary : Upp::Color(0xf0, 0xf8, 0xff);
    const Upp::Color stage_sub = pal_.high_contrast ? pal_.text_muted : Upp::Color(0xb8, 0xd8, 0xec);
    title_lbl_.SetInk(stage_fg).SetFont(Upp::StdFont(24).Bold());
    artist_lbl_.SetInk(stage_sub).SetFont(Upp::StdFont(15));
    format_lbl_.SetInk(stage_sub).SetFont(Upp::StdFont(12));
    metrics_lbl_.SetInk(stage_sub).SetFont(Upp::StdFont(11));
    time_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(11));
    vol_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(11));
    prev_btn_.SetImage(render_svg_icon_transparent(assets::kSvgPrev_cstr(), 14, pal_.text_primary));
    stop_btn_.SetImage(render_svg_icon_transparent(assets::kSvgStop_cstr(), 13, pal_.text_primary));
    next_btn_.SetImage(render_svg_icon_transparent(assets::kSvgNext_cstr(), 14, pal_.text_primary));
    exit_btn_.SetImage(render_svg_icon_transparent(assets::kSvgActualSize_cstr(), 14, pal_.text_primary));
    refresh_transport();
}

void UppFullScreenWindow::refresh_transport() {
    if (!player_) return;
    syncing_ = true;
    if (player_->has_loaded_track()) {
        const auto &item = player_->current_item();
        const auto &meta = player_->current_meta();
        std::string t = meta.tag_value("title");
        if (t.empty()) t = item.display_name();
        std::string a = meta.tag_value("artist");
        const std::string al = meta.tag_value("album");
        if (!a.empty() && !al.empty()) a += " -- " + al;
        else if (a.empty()) a = al;
        set_plain_label(title_lbl_, t);
        set_plain_label(artist_lbl_, a.empty() ? "7ZLAF Studio" : a);
        const bool is_zlaf = !item.is_cd_track && zlaf::studio::ascii_iends_with(item.file_path, ".7zlaf");
        set_plain_label(format_lbl_, zlaf::studio::format_track_codec_line(meta, is_zlaf));
        set_plain_label(metrics_lbl_, zlaf::studio::format_track_size_metrics(meta));
    } else {
        title_lbl_.SetText("7ZLAF Studio -- Full Screen Stage");
        artist_lbl_.SetText("No track loaded");
        set_plain_label(format_lbl_, player_->last_output_status());
        metrics_lbl_.SetText("");
    }

    const double dur = player_->has_loaded_track() ? std::max(0.0, player_->duration_seconds()) : 0.0;
    const double pos = player_->has_loaded_track() ? std::clamp(player_->position_seconds(), 0.0, dur) : 0.0;
    seek_slider_.Enable(dur > 0.0);
    seek_slider_.SetValueQuiet(dur > 0.0 ? static_cast<int>(std::lround((pos / dur) * 1000.0)) : 0);
    time_lbl_.SetLabel(to_upp(fmt_mm_ss(pos) + " / " + fmt_mm_ss(dur)));

    const bool active_play = player_->is_playing() && !player_->is_paused();
    play_btn_.SetLabel(active_play ? "Pause" : "Play");
    play_btn_.SetImage(render_svg_icon_transparent(
        active_play ? assets::kSvgPause_cstr() : assets::kSvgPlay_cstr(), 14, pal_.accent
    ));
    shuffle_btn_.SetLabel(player_->shuffle_enabled() ? "Shuffle: On" : "Shuffle: Off");
    shuffle_btn_.SetImage(render_svg_icon_transparent(
        assets::kSvgShuffle_cstr(), 14, player_->shuffle_enabled() ? pal_.accent : pal_.text_primary
    ));
    const std::string lm = player_->loop_mode();
    loop_btn_.SetLabel(lm == "one" ? "Loop: One" : (lm == "all" ? "Loop: All" : "Loop: Off"));
    loop_btn_.SetImage(render_svg_icon_transparent(
        assets::kSvgLoop_cstr(), 14, (lm != "off") ? pal_.accent : pal_.text_primary
    ));

    const bool vol_bypass = player_->exclusive_enabled() ||
                            (player_->has_loaded_track() && player_->current_item().is_cd_track && player_->cd_dsp_bypass());
    vol_slider_.Enable(!vol_bypass);
    vol_slider_.SetValueQuiet(player_->volume_percent());
    syncing_ = false;
}

void UppFullScreenWindow::set_spectrum_levels(const std::array<int, 15> &levels) {
    spectrum_.set_levels(levels);
}

bool UppFullScreenWindow::Key(Upp::dword key, int count) {
    if (key == Upp::K_ESCAPE || key == Upp::K_F11) {
        Close();
        if (on_exit_fullscreen_) on_exit_fullscreen_();
        return true;
    }
    if (key == Upp::K_SPACE) {
        if (player_) player_->toggle_play_pause();
        return true;
    }
    return Upp::TopWindow::Key(key, count);
}

void UppFullScreenWindow::Layout() {
    const Upp::Size sz = GetSize();
    const int stage_w = std::clamp(sz.cx - 120, 560, 1140);
    const int stage_h = std::clamp(sz.cy - 210, 320, 560);
    const int sx = (sz.cx - stage_w) / 2;
    const int sy = std::max(28, (sz.cy - 110 - stage_h) / 2);
    stage_card_.SetRect(sx, sy, stage_w, stage_h);

    const int art_s = std::clamp(stage_h - 170, 150, 240);
    art_ctrl_.SetRect(28, 28, art_s, art_s);
    const int tx = 48 + art_s;
    const int tw = std::max(180, stage_w - tx - 28);
    title_lbl_.SetRect(tx, 34, tw, 36);
    artist_lbl_.SetRect(tx, 74, tw, 26);
    format_lbl_.SetRect(tx, 106, tw, 22);
    metrics_lbl_.SetRect(tx, 132, tw, 22);
    spectrum_.SetRect(28, 44 + art_s, stage_w - 56, std::max(72, stage_h - art_s - 68));

    const int bar_h = 84;
    transport_card_.SetRect(24, sz.cy - bar_h - 18, std::max(400, sz.cx - 48), bar_h);
    const int bw = transport_card_.GetSize().cx;
    seek_slider_.SetRect(16, 10, std::max(120, bw - 130), 20);
    time_lbl_.SetRect(bw - 108, 10, 92, 20);

    const int mid_x = bw / 2;
    shuffle_btn_.SetRect(mid_x - 246, 42, 108, 28);
    prev_btn_.SetRect(mid_x - 132, 42, 44, 28);
    play_btn_.SetRect(mid_x - 82, 42, 82, 28);
    stop_btn_.SetRect(mid_x + 6, 42, 72, 28);
    next_btn_.SetRect(mid_x + 84, 42, 44, 28);
    loop_btn_.SetRect(mid_x + 134, 42, 108, 28);

    vol_lbl_.SetRect(16, 46, 52, 20);
    vol_slider_.SetRect(70, 46, 120, 20);
    exit_btn_.SetRect(bw - 186, 42, 170, 28);
}

/* =========================================================================
 * UppFirstRunSetupDialog
 * ========================================================================= */
UppFirstRunSetupDialog::UppFirstRunSetupDialog(
    zlaf::studio::SettingsStore *settings,
    std::filesystem::path xdg_data_home_override,
    const Upp::Image &app_icon
)
    : settings_(settings)
    , xdg_override_(std::move(xdg_data_home_override)) {
    Title("Welcome to 7ZLAF Studio -- Initial Setup");
    Sizeable();
    SetMinSize(Upp::Size(560, 500));
    SetRect(0, 0, 740, 580);
    if (!app_icon.IsEmpty()) {
        Icon(app_icon);
        logo_.set_image(app_icon);
    }

    title_lbl_.SetText(to_upp(std::string("Welcome to 7ZLAF Studio ") + zlaf::studio::kStudioVersion));
    subtitle_lbl_.SetText(
        "Configure your initial default folders, appearance theme, V6 parallel lossless encoder mode, and optical CD preferences. "
        "All choices can be changed at any time under Settings."
    );

    output_lbl_.SetLabel("Default output folder for CD rips and .7ZLAF conversions:");
    output_edit_.SetData(to_upp(zlaf::studio::default_output_folder(settings_)));
    browse_btn_.SetLabel("Browse...");

    theme_lbl_.SetLabel("Appearance color theme:");
    theme_combo_.Add("system", "Use system setting (Auto Dark / Light Aero)");
    theme_combo_.Add("dark", "Dark Frutiger Aero");
    theme_combo_.Add("light", "Light Frutiger Aero");
    theme_combo_.SetData(to_upp(settings_ ? settings_->get_string("appearance/theme", "system") : "system"));

    backend_lbl_.SetLabel("Default .7ZLAF V6 parallel encoder mode:");
    for (const auto &spec : zlaf::studio::encoder_backend_specs()) {
        backend_combo_.Add(to_upp(spec.id), to_upp(spec.label));
    }
    const std::string cur_be = zlaf::studio::normalize_encoder_backend_id(
        settings_ ? settings_->get_string("conversion/encoder_backend", ZLAF_BACKEND_V6_STANDARD)
                  : std::string(ZLAF_BACKEND_V6_STANDARD)
    );
    backend_combo_.SetData(to_upp(cur_be));
    backend_note_.SetText(to_upp(zlaf::studio::format_encoder_budget_notice(cur_be)));

    cd_autoload_chk_.SetLabel("Automatically load inserted audio CDs into player queue (never auto-plays)");
    cd_autoload_chk_.Set(settings_ ? (settings_->get_bool("placeholders/cd_auto_load_var", true) ? 1 : 0) : 1);

    cd_online_chk_.SetLabel("Automatically look up CD metadata and cover art online (MusicBrainz + Cover Art Archive)");
    cd_online_chk_.Set(settings_ ? (settings_->get_bool("cd/auto_online_metadata", true) ? 1 : 0) : 1);

    xdg_chk_.SetLabel("Install user desktop launcher and .7ZLAF / .7ZART MIME file associations");
    xdg_chk_.Set(1);

    footer_note_.SetText("This setup window appears only once on a fresh install and preserves preferences across upgrades.");
    save_btn_.SetLabel("Save && Launch 7ZLAF Studio");

    browse_btn_.WhenAction = [this]() {
        const std::string picked = pick_folder_dialog(
            native_window_handle(*this),
            "Select default 7ZLAF output folder",
            to_std(output_edit_.GetData())
        );
        if (!picked.empty()) output_edit_.SetData(to_upp(picked));
    };
    backend_combo_.WhenAction = [this]() {
        backend_note_.SetText(to_upp(zlaf::studio::format_encoder_budget_notice(to_std(backend_combo_.GetData()))));
    };
    theme_combo_.WhenAction = [this]() {
        const std::string t = to_std(theme_combo_.GetData());
        const bool dark = (t == "dark") || (t != "light" && zlaf::studio::platform::is_windows_dark_app_theme());
        apply_theme(UppAeroPalette::make(dark, true, zlaf::studio::platform::is_windows_high_contrast()));
    };
    save_btn_.WhenAction = [this]() {
        apply_selected_settings();
        Close();
    };

    Add(logo_);
    Add(title_lbl_);
    Add(subtitle_lbl_);
    Add(card_);
    card_.Add(output_lbl_);
    card_.Add(output_edit_);
    card_.Add(browse_btn_);
    card_.Add(theme_lbl_);
    card_.Add(theme_combo_);
    card_.Add(backend_lbl_);
    card_.Add(backend_combo_);
    card_.Add(backend_note_);
    card_.Add(cd_autoload_chk_);
    card_.Add(cd_online_chk_);
    card_.Add(xdg_chk_);
    Add(footer_note_);
    Add(save_btn_);

    const std::string t = to_std(theme_combo_.GetData());
    const bool dark = (t == "dark") || (t != "light" && zlaf::studio::platform::is_windows_dark_app_theme());
    apply_theme(UppAeroPalette::make(dark, true, zlaf::studio::platform::is_windows_high_contrast()));
}

void UppFirstRunSetupDialog::apply_selected_settings() {
    if (!settings_) return;
    const std::string raw_out = zlaf::studio::trim_ascii(to_std(output_edit_.GetData()));
    if (!raw_out.empty()) {
        std::error_code ec;
        const auto p = std::filesystem::weakly_canonical(zlaf::studio::u8_to_path(raw_out), ec);
        const std::string norm = zlaf::studio::path_to_native_u8(ec ? zlaf::studio::u8_to_path(raw_out) : p);
        settings_->set_string("setup/default_output_dir", norm);
    }
    const std::string theme = to_std(theme_combo_.GetData());
    settings_->set_string("appearance/theme", (theme == "dark" || theme == "light") ? theme : "system");
    settings_->set_string(
        "conversion/encoder_backend",
        zlaf::studio::normalize_encoder_backend_id(to_std(backend_combo_.GetData()))
    );
    settings_->set_bool("placeholders/cd_auto_load_var", cd_autoload_chk_.Get() != 0);
    settings_->set_bool("cd/auto_online_metadata", cd_online_chk_.Get() != 0);
    settings_->set_bool("setup/initial_setup_completed", true);

    if (xdg_chk_.Get() != 0 && (!xdg_override_.empty() || !zlaf::studio::platform::resolve_linux_xdg_data_home().empty())) {
        const auto exe_p = zlaf::studio::platform::get_win32_executable_dir() / "7ZLAF-Studio";
        if (zlaf::studio::platform::install_user_xdg_integration(
                xdg_override_.empty() ? zlaf::studio::platform::resolve_linux_xdg_data_home() : xdg_override_,
                zlaf::studio::path_to_u8(exe_p)
            )) {
            settings_->set_bool("setup/xdg_desktop_installed", true);
        }
    }
    settings_->save();
}

void UppFirstRunSetupDialog::apply_theme(const UppAeroPalette &pal) {
    pal_ = pal;
    card_.set_palette(pal_);
    title_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(16).Bold());
    subtitle_lbl_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(11));
    output_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(11).Bold());
    theme_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(11).Bold());
    backend_lbl_.SetInk(pal_.text_primary).SetFont(Upp::StdFont(11).Bold());
    backend_note_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(10));
    footer_note_.SetInk(pal_.text_muted).SetFont(Upp::StdFont(10));
    browse_btn_.SetImage(render_svg_icon_transparent(assets::kSvgFolder_cstr(), 13, pal_.text_primary));
    save_btn_.SetImage(render_svg_icon_transparent(assets::kSvgSave_cstr(), 14, pal_.accent));
    Refresh();
}

void UppFirstRunSetupDialog::Paint(Upp::Draw &w) {
    w.DrawRect(GetSize(), pal_.dialog_bg);
}

void UppFirstRunSetupDialog::Layout() {
    const Upp::Size sz = GetSize();
    const int pad = 16;
    const int w = std::max(240, sz.cx - 2 * pad);

    logo_.SetRect(pad, 14, 42, 42);
    title_lbl_.SetRect(pad + 52, 12, w - 52, 24);
    subtitle_lbl_.SetRect(pad + 52, 38, w - 52, 34);

    const int card_top = 80;
    const int card_h = std::max(280, sz.cy - card_top - 64);
    card_.SetRect(pad, card_top, w, card_h);

    const int cw = w - 28;
    int y = 14;
    output_lbl_.SetRect(14, y, cw, 18); y += 22;
    output_edit_.SetRect(14, y, std::max(100, cw - 96), 24);
    browse_btn_.SetRect(w - 14 - 88, y, 88, 24); y += 34;

    theme_lbl_.SetRect(14, y, cw, 18); y += 22;
    theme_combo_.SetRect(14, y, cw, 24); y += 34;

    backend_lbl_.SetRect(14, y, cw, 18); y += 22;
    backend_combo_.SetRect(14, y, cw, 24); y += 28;
    backend_note_.SetRect(14, y, cw, 32); y += 38;

    cd_autoload_chk_.SetRect(14, y, cw, 22); y += 28;
    cd_online_chk_.SetRect(14, y, cw, 22); y += 28;
    xdg_chk_.SetRect(14, y, cw, 22);

    footer_note_.SetRect(pad, sz.cy - 44, std::max(120, w - 220), 28);
    save_btn_.SetRect(sz.cx - pad - 208, sz.cy - 42, 208, 28);
}

} // namespace zlaf::upp
