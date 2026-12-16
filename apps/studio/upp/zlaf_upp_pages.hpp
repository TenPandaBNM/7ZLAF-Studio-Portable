#pragma once

#include "upp/zlaf_upp_common.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace zlaf::upp {

struct PageSettingsAccess {
    zlaf::studio::SettingsStore *store = nullptr;
    std::function<void *()> owner_hwnd;
    std::function<std::string()> selected_encoder_backend;
    std::function<bool(const char *toggle_key)> get_toggle;
    std::function<void(const char *toggle_key, bool val)> set_toggle;
    std::function<bool()> cd_auto_online_metadata;
    std::function<void(uint64_t done, uint64_t total, bool active)> set_taskbar_progress;
};

/** Inline manual online metadata & cover art search panel (CD, Single-track, Batch). */
class UppManualSearchPanel : public AeroCardPane {
public:
    UppManualSearchPanel(
        zlaf::studio::PlayerController *player,
        std::string mode,
        std::function<void(const zlaf::studio::OnlineMetadataCandidate &, const std::vector<uint8_t> &)> on_apply,
        std::function<std::string()> default_query_fn,
        std::function<const zlaf::studio::CdDiscToc *()> toc_fn = {},
        std::function<bool()> embed_art_fn = {}
    );

    void seed_default_query_if_empty();
    void clear_results(std::string_view message = "No result selected.");
    void update_buttons();
    void apply_theme(const UppAeroPalette &pal);

    void Layout() override;

    Upp::EditString &query_edit() noexcept { return query_edit_; }
    Upp::DropList &provider_combo() noexcept { return provider_combo_; }

private:
    void run_search();
    void on_selection_changed();
    void apply_selected();
    static std::string format_candidate_row(const zlaf::studio::OnlineMetadataCandidate &c, std::string_view mode);

    zlaf::studio::PlayerController *player_ = nullptr;
    std::string mode_;
    std::function<void(const zlaf::studio::OnlineMetadataCandidate &, const std::vector<uint8_t> &)> on_apply_;
    std::function<std::string()> default_query_fn_;
    std::function<const zlaf::studio::CdDiscToc *()> toc_fn_;
    std::function<bool()> embed_art_fn_;

    Upp::Label info_lbl_;
    Upp::EditString query_edit_;
    Upp::DropList provider_combo_;
    Upp::Button search_btn_;
    Upp::ArrayCtrl results_list_;
    AlbumArtCtrl preview_art_;
    Upp::Label preview_text_;
    Upp::Button apply_btn_;

    std::vector<zlaf::studio::OnlineMetadataCandidate> candidates_;
    std::vector<uint8_t> current_preview_art_;
    int preview_token_ = 0;
};

/** CD Ripper page (optical drive TOC, Secure/Fast, C2, CTDB whole-disc verify/RS repair, MusicBrainz). */
class UppDiscPage : public Upp::ParentCtrl {
public:
    UppDiscPage(
        zlaf::studio::PlayerController *player,
        PageSettingsAccess access,
        std::function<void(const std::vector<std::string> &)> add_files_to_queue,
        std::function<void(
            const zlaf::studio::CdDiscToc &,
            const zlaf::studio::OnlineMetadataCandidate *,
            const std::vector<uint8_t> &
        )> play_cd_tracks,
        std::function<void(
            const zlaf::studio::CdDiscToc &,
            const zlaf::studio::OnlineMetadataCandidate *,
            const std::vector<uint8_t> &,
            bool
        )> sync_cd_queue,
        std::function<void(const std::string &)> remove_cd_queue,
        std::function<void()> on_disc_state_changed
    );

    const std::vector<std::string> &known_drives() const noexcept { return drive_list_; }
    std::string selected_drive() const;
    const std::optional<zlaf::studio::CdDiscToc> &current_toc() const noexcept { return toc_; }
    const std::optional<zlaf::studio::OnlineMetadataCandidate> &disc_meta_result() const noexcept { return disc_meta_result_; }
    const std::vector<uint8_t> &disc_artwork() const noexcept { return disc_artwork_; }

    void select_drive(std::string_view device);
    void refresh_drives();
    void scan();
    void eject();
    void poll_disc();
    void load_or_play_from_player(bool play_immediately);
    void on_auto_detect_toggled(bool enabled);
    void on_auto_metadata_toggled(bool enabled);
    void update_format_ui();
    void update_buttons();
    void apply_theme(const UppAeroPalette &pal);

    void Layout() override;

    /* Test / self-test introspection */
    Upp::DropList &drives_combo() noexcept { return drives_; }
    Upp::DropList &read_mode_combo() noexcept { return read_mode_; }
    Upp::DropList &output_format_combo() noexcept { return output_format_; }
    Upp::DropList &profile_combo() noexcept { return profile_; }
    Upp::EditString &artist_entry() noexcept { return artist_entry_; }
    UppManualSearchPanel &manual_search_panel() noexcept { return manual_search_; }
    void set_manual_search_open_for_test(bool open) {
        manual_search_toggle_.Set(open ? 1 : 0);
        manual_search_.Show(open);
        Layout();
    }

private:
    void clear_disc(std::string_view device = {});
    void disc_loaded(const zlaf::studio::CdDiscToc &toc, bool auto_queue);
    void start_auto_lookup_for_toc(const zlaf::studio::CdDiscToc &toc, int expected_gen);
    void display_metadata(
        const zlaf::studio::CdDiscToc &toc,
        const zlaf::studio::OnlineMetadataCandidate &res,
        std::string_view source_kind
    );
    void lookup_metadata();
    void rip();
    void apply_inline_manual_edits();
    void apply_manual_metadata(
        const zlaf::studio::OnlineMetadataCandidate &cand,
        const std::vector<uint8_t> &artwork
    );
    void sync_queue_for_current_disc(bool only_if_present);

    std::string selected_read_mode() const;
    std::string selected_output_format() const;
    std::string selected_encoder_backend() const;
    bool profile_should_be_enabled(bool busy) const;

    zlaf::studio::PlayerController *player_ = nullptr;
    PageSettingsAccess access_;
    std::function<void(const std::vector<std::string> &)> add_files_to_queue_;
    std::function<void(
        const zlaf::studio::CdDiscToc &,
        const zlaf::studio::OnlineMetadataCandidate *,
        const std::vector<uint8_t> &
    )> play_cd_tracks_;
    std::function<void(
        const zlaf::studio::CdDiscToc &,
        const zlaf::studio::OnlineMetadataCandidate *,
        const std::vector<uint8_t> &,
        bool
    )> sync_cd_queue_;
    std::function<void(const std::string &)> remove_cd_queue_;
    std::function<void()> on_disc_state_changed_;

    AeroCardPane card_;
    Upp::Label title_lbl_;
    Upp::Label notice_lbl_;

    Upp::Label drive_lbl_;
    Upp::DropList drives_;
    std::vector<std::string> drive_list_;

    Upp::Label read_mode_lbl_;
    Upp::DropList read_mode_;
    Upp::Label output_format_lbl_;
    Upp::DropList output_format_;
    Upp::Label profile_lbl_;
    Upp::DropList profile_;
    Upp::Label output_lbl_;
    Upp::EditString output_edit_;
    Upp::Button browse_output_btn_;
    Upp::Label offset_lbl_;
    Upp::EditIntSpin read_offset_spin_;
    Upp::Label format_notice_;

    Upp::Button refresh_btn_;
    Upp::Button scan_btn_;
    Upp::Button lookup_btn_;
    Upp::Button eject_btn_;
    Upp::Button rip_btn_;
    Upp::Option manual_search_toggle_;
    UppManualSearchPanel manual_search_;

    Upp::Label artist_lbl_;
    Upp::EditString artist_entry_;
    Upp::Label album_lbl_;
    Upp::EditString album_entry_;
    Upp::Label year_lbl_;
    Upp::EditString year_entry_;
    Upp::Label disc_metadata_;

    Upp::ArrayCtrl table_;
    Upp::EditString track_title_inline_edit_;
    Upp::Button cancel_btn_;

    std::optional<zlaf::studio::CdDiscToc> toc_;
    std::optional<zlaf::studio::OnlineMetadataCandidate> disc_meta_result_;
    std::vector<uint8_t> disc_artwork_;
    std::string detected_signature_;
    std::string last_toc_signature_;
    std::string monitor_error_;
    bool artist_user_dirty_ = false;
    bool album_user_dirty_ = false;
    bool year_user_dirty_ = false;
    std::vector<bool> track_title_user_dirty_;
    int disc_epoch_ = 0;
    int metadata_generation_ = 0;
    std::string metadata_source_ = "none";
    bool updating_metadata_ui_ = false;
    zlaf::studio::MetadataHydrator hydrator_;
    zlaf::studio::HydratedTrackMeta hydrated_;
};

/** Single-track & Batch folder lossless .7ZLAF V6 converter page. */
class UppConversionPage : public Upp::ParentCtrl {
public:
    UppConversionPage(
        zlaf::studio::PlayerController *player,
        bool batch,
        PageSettingsAccess access,
        std::function<void(const std::vector<std::string> &)> add_files_to_queue = {}
    );

    std::string selected_profile() const;
    void set_source_path(std::string_view path);
    void refresh_encoder_notice();
    void update_buttons();
    void apply_theme(const UppAeroPalette &pal);

    void Layout() override;

    /* Test / self-test introspection */
    Upp::EditString &artist_edit() noexcept { return artist_edit_; }
    Upp::EditString &album_edit() noexcept { return album_edit_; }
    Upp::EditString &year_edit() noexcept { return year_edit_; }
    Upp::DropList &profile_combo() noexcept { return profile_; }

private:
    void browse_source();
    void browse_output();
    void browse_artwork();
    void lookup_missing_online();
    void apply_manual_metadata(
        const zlaf::studio::OnlineMetadataCandidate &cand,
        const std::vector<uint8_t> &artwork
    );
    void start_encode();
    std::string selected_encoder_backend() const;

    zlaf::studio::PlayerController *player_ = nullptr;
    bool batch_ = false;
    PageSettingsAccess access_;
    std::function<void(const std::vector<std::string> &)> add_files_to_queue_;

    AeroCardPane card_;
    Upp::Label title_lbl_;
    Upp::Label encoder_notice_;

    Upp::Label source_lbl_;
    Upp::EditString source_edit_;
    Upp::Button browse_source_btn_;

    Upp::Label output_lbl_;
    Upp::EditString output_edit_;
    Upp::Button browse_output_btn_;

    Upp::Label profile_lbl_;
    Upp::DropList profile_;

    Upp::Label track_title_lbl_;
    Upp::EditString track_title_edit_;
    Upp::Label artist_lbl_;
    Upp::EditString artist_edit_;
    Upp::Label album_lbl_;
    Upp::EditString album_edit_;
    Upp::Label year_lbl_;
    Upp::EditString year_edit_;

    Upp::Label artwork_lbl_;
    Upp::EditString artwork_edit_;
    Upp::Button browse_artwork_btn_;
    Upp::Option recursive_chk_;
    Upp::Label artwork_status_;

    Upp::Button lookup_btn_;
    Upp::Option manual_search_toggle_;
    UppManualSearchPanel manual_search_;

    Upp::Label footer_note_;
    Upp::Button start_btn_;
    Upp::Button cancel_btn_;

    std::vector<uint8_t> manual_artwork_bytes_;
    bool title_user_dirty_ = false;
    bool artist_user_dirty_ = false;
    bool album_user_dirty_ = false;
    bool year_user_dirty_ = false;
    zlaf::studio::MetadataHydrator hydrator_;
    zlaf::studio::HydratedTrackMeta hydrated_;
};

/** Zero-re-encode .7ZLAF v5 Metadata & Cover Art Editor page. */
class UppMetadataPage : public Upp::ParentCtrl {
public:
    UppMetadataPage(zlaf::studio::PlayerController *player, PageSettingsAccess access);

    void load_source(std::string_view path);
    void refresh_encoder_version_labels(std::string_view backend_id);
    void update_buttons();
    void apply_theme(const UppAeroPalette &pal);

    void Layout() override;

private:
    void browse_source();
    void browse_output();
    void browse_artwork();
    void save_copy();

    zlaf::studio::PlayerController *player_ = nullptr;
    PageSettingsAccess access_;

    AeroCardPane card_;
    Upp::Label editor_title_;
    Upp::Label notice_lbl_;

    Upp::Label source_lbl_;
    Upp::EditString source_edit_;
    Upp::Button browse_source_btn_;

    Upp::Label output_lbl_;
    Upp::EditString output_edit_;
    Upp::Button browse_output_btn_;

    Upp::Label title_lbl_;
    Upp::EditString title_edit_;
    Upp::Label artist_lbl_;
    Upp::EditString artist_edit_;
    Upp::Label album_lbl_;
    Upp::EditString album_edit_;
    Upp::Label year_lbl_;
    Upp::EditString year_edit_;

    Upp::Label provenance_lbl_;
    Upp::Label provenance_val_;

    Upp::Label artwork_lbl_;
    Upp::EditString artwork_edit_;
    Upp::Button browse_artwork_btn_;

    Upp::Option remove_art_chk_;
    Upp::Label art_status_;

    Upp::Button save_btn_;
    Upp::Button cancel_btn_;
};

} // namespace zlaf::upp
