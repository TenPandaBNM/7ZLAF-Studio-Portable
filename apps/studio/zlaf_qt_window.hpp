#pragma once

#include "zlaf_qt_media.hpp"
#include "zlaf_qt_pages.hpp"
#include "zlaf_qt_widgets.hpp"

#include <QBoxLayout>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QStackedWidget>
#include <QTableWidget>
#include <QPlainTextEdit>
#include <QTextBrowser>
#include <QToolButton>

#include <deque>
#include <functional>
#include <memory>
#include <vector>

namespace zlaf::qt {

class WindowsMediaIntegration;

class PreviewWindow : public QMainWindow, public AppearanceOwner {
    Q_OBJECT
public:
    explicit PreviewWindow(QSettings *custom_settings = nullptr, QWidget *parent = nullptr);
    ~PreviewWindow() override;

    /* AppearanceOwner */
    bool is_wayland_opacity() const override { return wayland_opacity_; }
    bool is_dark_theme() const override;
    void register_appearance_dialog(QWidget *dialog) override;
    void apply_dialog_appearance(QWidget *dialog) override;

    void open_paths(const QStringList &raw_paths, bool autoplay = false);
    void refresh_system_info();

    /* Programmatic accessors for --self-test and --dump-screenshots */
    void select_page_index(int index);
    AppearanceDialog *settings_dialog() const { return settings_dialog_; }
    WrappingSettingsTabs *settings_tabs() const { return settings_tabs_; }
    PortraitMiniPlayer *mini_player() const { return mini_player_; }
    AppearanceDialog *full_screen_player() const { return full_screen_player_; }
    AppearanceDialog *create_about_dialog_instance();
    AppearanceDialog *create_changelog_dialog_instance(QWidget *parent_widget);
    AppearanceDialog *create_licenses_dialog_instance(QWidget *parent_widget);
    void open_mini_player();
    void open_full_screen();
    MediaController *media_controller() const { return media_; }
    AudioQueue *audio_queue() { return &audio_queue_; }
    ConversionPage *batch_conversion_page() const { return batch_conversion_; }
    QCheckBox *placeholder_toggle(const QString &key) const { return placeholder_toggles_.value(key, nullptr); }

protected:
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private:
    struct TransportControls {
        bool compact = false;
        QSlider *progress = nullptr;
        QLabel *time = nullptr;
        QLabel *track_label = nullptr;
        QToolButton *shuffle = nullptr;
        QToolButton *loop = nullptr;
        QPushButton *previous = nullptr;
        QPushButton *play = nullptr;
        QPushButton *stop = nullptr;
        QPushButton *next = nullptr;
        QSlider *volume = nullptr;
    };

    struct DiagnosticEntry {
        QString stamp;
        QString category;
        QString message;
        QString level = QStringLiteral("INFO");
        bool verbose_only = false;
    };

    QWidget *build_player_page();
    QWidget *build_queue_page();
    QWidget *wrap_service_page(QWidget *content);
    QFrame *build_transport(bool compact = false);
    QToolButton *create_settings_button();
    QVBoxLayout *create_settings_tab(const QString &title);
    void create_system_info_tab();
    PortraitMiniPlayer *create_mini_player();
    AppearanceDialog *create_full_screen_player();
    QToolButton *make_mode_button(const QString &text, const QString &obj_name, const std::function<void()> &cb);

    void update_player_layout();
    void update_theme();
    void apply_native_appearance();
    void apply_glass_settings();
    void save_glass_settings();
    void update_encoder_backend_note();
    void sync_encoder_version_ui();
    void update_spectrum_processing_demand();
    void save_encoder_backend_setting();
    void save_cd_c2_setting();
    void save_cd_auto_metadata_setting();
    void save_placeholder_settings();
    void sync_settings();
    void reset_all_settings();

    void open_settings();
    void open_about();
    void open_changelog(QWidget *parent_widget);

    void add_audio_files();
    void add_audio_folder();
    void open_artwork_and_tags();
    void remove_queue_tracks();
    void clear_queue();
    void update_queue_view();
    void refresh_playback();
    void refresh_player_cd_panel();
    void display_track(const QueueItem &item, const TrackMetadataInfo &meta);
    void apply_artwork_bytes(const QByteArray &data, bool warn_invalid = false);
    void apply_equalizer();

    void append_diagnostic(const QString &category, const QString &message, const QString &level = QStringLiteral("INFO"), bool verbose_only = false);
    void append_verbose_diagnostic(const QString &category, const QString &message, const QString &level = QStringLiteral("DEBUG"));
    void emit_diagnostics_environment_banner();
    QString resolve_zlaf_logs_dir(bool *used_fallback = nullptr) const;
    bool append_diagnostic_line_to_export(const QString &line);
    void flush_diagnostics_export();
    void export_diagnostics_now();
    bool diagnostics_verbose_enabled() const;
    bool diagnostics_export_enabled() const;
    QString infer_diagnostic_category(const QString &message) const;
    void refresh_diagnostics_views();
    void append_diagnostic_line_to_terminal(const QString &formatted_line, bool verbose_only);
    void clear_diagnostics_log();
    void report_media_status(const QString &message);
    void report_media_error(const QString &message);
    int show_message(
        QWidget *parent_w,
        QMessageBox::Icon icon,
        const QString &title,
        const QString &text,
        QMessageBox::StandardButtons buttons,
        QMessageBox::StandardButton default_btn
    );

    void on_audio_inventory_changed(const std::vector<AudioEndpointChoice> &devices);
    void on_audio_device_added(const AudioEndpointChoice &device);

    QSettings *settings_ = nullptr;
    AudioQueue audio_queue_;
    MediaController *media_ = nullptr;
    AudioDeviceMonitor *audio_device_monitor_ = nullptr;
    QThread *system_info_worker_ = nullptr;
#ifdef _WIN32
    WindowsMediaIntegration *win_media_ = nullptr;
#endif

    bool wayland_opacity_ = false;
    bool opacity_supported_ = true;
    bool mica_supported_ = false;
    bool suppress_modals_ = false;
    bool destroying_ = false;

    std::vector<QPointer<QWidget>> appearance_dialogs_;
    std::vector<TransportControls> transports_;
    QMap<QString, TrackMetadataInfo> track_metadata_;
    std::deque<DiagnosticEntry> diagnostic_entries_;

    /* Main chrome */
    QGraphicsOpacityEffect *content_opacity_ = nullptr;
    std::vector<QToolButton *> tab_buttons_;
    QListWidget *navigation_ = nullptr;
    QStackedWidget *pages_ = nullptr;
    QLabel *shared_diagnostics_bar_ = nullptr;

    /* Player page widgets */
    GlassBackground *player_glass_ = nullptr;
    QBoxLayout *player_columns_ = nullptr;
    QWidget *player_main_ = nullptr;
    QWidget *player_inspector_ = nullptr;
    QLabel *audio_format_ = nullptr;
    QLabel *audio_metrics_ = nullptr;
    SpectrumPreview *main_spectrum_ = nullptr;
    SpectrumPreview *full_screen_spectrum_ = nullptr;
    QLabel *player_cd_art_ = nullptr;
    QLabel *player_cd_status_ = nullptr;
    QComboBox *player_cd_drives_ = nullptr;
    std::vector<QPushButton *> player_cd_buttons_;
    QByteArray last_cd_panel_art_;
    bool cd_panel_art_initialized_ = false;

    QListWidget *queue_list_ = nullptr;
    QLabel *queue_count_ = nullptr;
    QPushButton *clear_player_queue_button_ = nullptr;
    QLabel *output_status_ = nullptr;
    std::vector<QSlider *> eq_sliders_;
    QLabel *activity_ = nullptr;

    /* Queue page */
    QTableWidget *queue_table_ = nullptr;
    int last_selected_queue_row_ = -1;
    bool seeking_guard_ = false;

    /* Feature pages */
    DiscPage *disc_page_ = nullptr;
    ConversionPage *single_conversion_ = nullptr;
    ConversionPage *batch_conversion_ = nullptr;
    MetadataPage *metadata_editor_ = nullptr;

    /* Companion views */
    PortraitMiniPlayer *mini_player_ = nullptr;
    AppearanceDialog *full_screen_player_ = nullptr;
    GlassBackground *full_screen_glass_ = nullptr;

    /* Settings dialog & controls */
    AppearanceDialog *settings_dialog_ = nullptr;
    QLabel *runtime_info_ = nullptr;
    WrappingSettingsTabs *settings_tabs_ = nullptr;
    QComboBox *theme_combo_ = nullptr;
    QCheckBox *mica_checkbox_ = nullptr;
    QLabel *mica_status_ = nullptr;
    QCheckBox *glass_checkbox_ = nullptr;
    QLabel *opacity_label_ = nullptr;
    QSlider *opacity_slider_ = nullptr;
    QLabel *glass_status_ = nullptr;
    QCheckBox *shaft_checkbox_ = nullptr;
    QLabel *shaft_label_ = nullptr;
    QSlider *shaft_slider_ = nullptr;
    QLabel *blur_label_ = nullptr;
    QSlider *blur_slider_ = nullptr;
    QLabel *edge_label_ = nullptr;
    QSlider *edge_slider_ = nullptr;

    QMap<QString, QCheckBox *> placeholder_toggles_;
    QCheckBox *cd_auto_metadata_checkbox_ = nullptr;
    QCheckBox *cd_playback_auto_metadata_checkbox_ = nullptr;
    QCheckBox *cd_playback_c2_checkbox_ = nullptr;
    PlaybackOutputSettingsWidget *playback_output_ = nullptr;

    QComboBox *encoder_backend_combo_ = nullptr;
    QLabel *encoder_backend_note_ = nullptr;
    EncoderBenchmarkPanel *encoder_benchmark_ = nullptr;

    QTextBrowser *diagnostics_terminal_ = nullptr;
    QPlainTextEdit *encoder_log_view_ = nullptr;
    QPushButton *export_diagnostics_button_ = nullptr;
    QString diagnostics_export_dir_;
    QString diagnostics_session_stamp_;
    bool diagnostics_banner_emitted_ = false;
    QPushButton *system_info_refresh_ = nullptr;
    QPushButton *system_info_copy_ = nullptr;
    QLabel *system_info_status_ = nullptr;
    QTextBrowser *system_info_report_ = nullptr;
    QLabel *settings_status_ = nullptr;
    QString startup_settings_warning_;
    bool startup_cd_polled_ = false;
};

} // namespace zlaf::qt
