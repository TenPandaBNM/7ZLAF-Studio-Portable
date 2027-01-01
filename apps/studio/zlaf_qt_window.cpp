#include "zlaf_qt_window.hpp"
#include "zlaf_qt_encoder_log.hpp"
#include "zlaf_qt_track_readout.hpp"
#include "zlaf_qt_styles.hpp"
#include "zlaf_qt_ui_guard.hpp"
#ifdef _WIN32
#include "zlaf_qt_win_media.hpp"
#endif

#include <QApplication>
#include <QPalette>
#include <QtGlobal>
#include <QClipboard>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QResizeEvent>
#include <QSaveFile>
#include <QScreen>
#include <QScrollArea>
#include <QSet>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyleHints>
#include <QSysInfo>
#include <QTemporaryFile>
#include <QTextCursor>
#include <QTextDocument>
#include <QThread>
#include <QUrl>
#include <QVBoxLayout>

#include <zlaf/zlaf_core.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace zlaf::qt {

PreviewWindow::PreviewWindow(QSettings *custom_settings, QWidget *parent)
    : QMainWindow(parent),
      settings_(custom_settings ? custom_settings
                                : new QSettings(QStringLiteral("7ZLAF Studio"), QStringLiteral("Qt Preview"), this)) {

    set_active_studio_settings(settings_);
    media_ = new MediaController(&audio_queue_, this);
    if (media_->encoder_log_sink()) {
        media_->encoder_log_sink()->set_diagnostics_sink([this](const QString &line) {
            append_diagnostic(QStringLiteral("encoder"), line, QStringLiteral("INFO"), true);
        });
    }
    const QString plat = QApplication::platformName().toLower();
    wayland_opacity_ = plat.startsWith(QStringLiteral("wayland"));
    opacity_supported_ = wayland_opacity_ ||
                         plat == QStringLiteral("windows") ||
                         plat == QStringLiteral("xcb") ||
                         plat == QStringLiteral("cocoa");
    mica_supported_ = windows_backdrop_supported();

    setObjectName(QStringLiteral("previewWindow"));
    if (wayland_opacity_) {
        setAttribute(Qt::WA_TranslucentBackground);
    }
    setWindowTitle(QStringLiteral("7ZLAF Studio %1").arg(QString::fromLatin1(kPreviewVersion)));
    resize(1200, 800);

    // Canonical original mark: multi-size ICO (taskbar/EXE) + full PNG (HiDPI chrome).
    QIcon win_icon(QStringLiteral(":/assets/7zlaf-studio.ico"));
    win_icon.addFile(QStringLiteral(":/assets/7zlaf-studio-icon.png"));
    if (win_icon.isNull()) {
        win_icon = QIcon(QStringLiteral(":/assets/7zlaf-studio-icon.png"));
    }
    setWindowIcon(win_icon);

    connect(media_, &MediaController::status, this, &PreviewWindow::report_media_status);
    connect(media_, &MediaController::job_failed, this, &PreviewWindow::report_media_error);
    connect(media_, &MediaController::changed, this, &PreviewWindow::refresh_playback);
    connect(media_, &MediaController::changed, this, &PreviewWindow::refresh_player_cd_panel);
    connect(media_, &MediaController::track_loaded, this, &PreviewWindow::display_track);
    connect(media_, &MediaController::spectrum_updated, this, [this](const std::array<int, 15> &levels) {
        if (main_spectrum_ && main_spectrum_->isVisible()) {
            main_spectrum_->set_levels(levels);
        }
        if (full_screen_spectrum_ && full_screen_player_ && full_screen_player_->isVisible()) {
            full_screen_spectrum_->set_levels(levels);
        }
    });

    auto *root = new QWidget();
    root->setObjectName(QStringLiteral("previewContent"));
    if (wayland_opacity_) {
        root->setAttribute(Qt::WA_StyledBackground);
        content_opacity_ = new QGraphicsOpacityEffect(root);
        root->setGraphicsEffect(content_opacity_);
    }
    setCentralWidget(root);

    auto *shell = new QVBoxLayout(root);
    shell->setContentsMargins(0, 0, 0, 0);
    shell->setSpacing(0);

    /* 1. Top Glossy Aero Header */
    auto *header = new QFrame();
    header->setObjectName(QStringLiteral("header"));
    auto *header_row = new QHBoxLayout(header);
    header_row->setContentsMargins(14, 8, 14, 8);
    header_row->addWidget(new HeaderLogo(win_icon));
    auto *brand = new QLabel(QStringLiteral("7ZLAF Studio"));
    brand->setObjectName(QStringLiteral("brand"));
    header_row->addWidget(brand);
    header_row->addStretch();
    auto *notice = new QLabel(QStringLiteral("%1 - Parallel encoding, metadata/artwork lookup and CD WAV/7ZLAF ripping")
                                  .arg(QString::fromLatin1(kPreviewVersion)));
    notice->setObjectName(QStringLiteral("notice"));
    notice->setWordWrap(true);
    header_row->addWidget(notice, 1);
    header_row->addWidget(create_settings_button());
    shell->addWidget(header);

    /* Companion Views */
    mini_player_ = create_mini_player();
    full_screen_player_ = create_full_screen_player();

    /* 2. Toolbar Tabs + Mini Player & Full Screen */
    auto *toolbar = new QFrame();
    toolbar->setObjectName(QStringLiteral("toolbar"));
    auto *tabs = new QHBoxLayout(toolbar);
    tabs->setContentsMargins(10, 4, 10, 4);
    const QStringList tab_names = {
        QStringLiteral("Player"),
        QStringLiteral("Queue"),
        QStringLiteral("CD ripper"),
        QStringLiteral("Single track"),
        QStringLiteral("Batch converter"),
        QStringLiteral("Metadata")
    };
    for (int i = 0; i < tab_names.size(); ++i) {
        auto *btn = new QToolButton();
        btn->setText(tab_names[i]);
        btn->setCheckable(true);
        connect(btn, &QToolButton::clicked, this, [this, i]() {
            navigation_->setCurrentRow(i);
        });
        tabs->addWidget(btn);
        tab_buttons_.push_back(btn);
    }
    tabs->addStretch();
    tabs->addWidget(make_mode_button(QStringLiteral("Mini player"), QStringLiteral("openMiniPlayer"), [this]() { open_mini_player(); }));
    tabs->addWidget(make_mode_button(QStringLiteral("Full screen"), QStringLiteral("openFullScreen"), [this]() { open_full_screen(); }));
    shell->addWidget(toolbar);

    /* 3. Workspace: Left Sidebar (190px) + Stacked Pages */
    auto *body = new QHBoxLayout();
    body->setSpacing(0);
    navigation_ = new QListWidget();
    navigation_->setFixedWidth(190);
    navigation_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    const QStringList nav_items = {
        QStringLiteral("Music player"),
        QStringLiteral("Play queue"),
        QStringLiteral("CD ripper"),
        QStringLiteral("Single track"),
        QStringLiteral("Batch converter"),
        QStringLiteral("Metadata")
    };
    const QStringList nav_icons = {
        QStringLiteral(":/icons/music_player.svg"),
        QStringLiteral(":/icons/play_queue.svg"),
        QStringLiteral(":/icons/cd_ripper.svg"),
        QStringLiteral(":/icons/single_track.svg"),
        QStringLiteral(":/icons/batch_converter.svg"),
        QStringLiteral(":/icons/metadata.svg")
    };
    for (int i = 0; i < nav_items.size(); ++i) {
        auto *item = new QListWidgetItem(nav_items[i]);
        const QIcon ico(nav_icons[i]);
        if (!ico.isNull()) {
            item->setIcon(ico);
            if (i < static_cast<int>(tab_buttons_.size())) {
                tab_buttons_[static_cast<size_t>(i)]->setIcon(ico);
                tab_buttons_[static_cast<size_t>(i)]->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
            }
        }
        navigation_->addItem(item);
    }

    pages_ = new QStackedWidget();
    pages_->addWidget(build_player_page());
    pages_->addWidget(build_queue_page());

    disc_page_ = new DiscPage(
        media_,
        settings_,
        encoder_backend_combo_,
        placeholder_toggles_.value(QStringLiteral("cd_savelog_var")),
        placeholder_toggles_.value(QStringLiteral("cd_autoload_var")),
        placeholder_toggles_.value(QStringLiteral("cd_use_c2_var")),
        placeholder_toggles_.value(QStringLiteral("cd_eject_done_var")),
        placeholder_toggles_.value(QStringLiteral("cd_auto_load_var")),
        cd_auto_metadata_checkbox_,
        placeholder_toggles_.value(QStringLiteral("cd_embed_art_var")),
        placeholder_toggles_.value(QStringLiteral("cd_ctdb_var")),
        [this](const QStringList &paths) {
            audio_queue_.add_files(paths);
            update_queue_view();
        },
        [this](const CdDiscToc &toc, const OnlineMetadataCandidate *meta, const QByteArray &art) {
            const auto created = audio_queue_.sync_cd_disc_tracks(toc, meta, art, false);
            update_queue_view();
            if (!created.empty()) {
                const int idx = audio_queue_.index_of_identity(created.front().identity());
                if (idx >= 0) {
                    navigation_->setCurrentRow(0);
                    media_->play_index(idx);
                }
            }
        },
        [this](const CdDiscToc &toc, const OnlineMetadataCandidate *meta, const QByteArray &art, bool only_if_present) {
            const auto updated = audio_queue_.sync_cd_disc_tracks(toc, meta, art, only_if_present);
            if (!updated.empty()) {
                update_queue_view();
            }
        },
        [this](const QString &dev) {
            if (media_->uses_cd_device(dev)) media_->release_cd_device(dev);
            if (audio_queue_.remove_cd_tracks(dev)) {
                update_queue_view();
            }
        },
        [this]() { refresh_player_cd_panel(); }
    );
    pages_->addWidget(wrap_service_page(disc_page_));

    single_conversion_ = new ConversionPage(
        media_,
        false,
        encoder_backend_combo_,
        placeholder_toggles_.value(QStringLiteral("embed_art_var"))
    );
    pages_->addWidget(wrap_service_page(single_conversion_));

    batch_conversion_ = new ConversionPage(
        media_,
        true,
        encoder_backend_combo_,
        placeholder_toggles_.value(QStringLiteral("batch_embed_art_var")),
        placeholder_toggles_.value(QStringLiteral("batch_override_tags_var")),
        placeholder_toggles_.value(QStringLiteral("batch_autoload_var")),
        placeholder_toggles_.value(QStringLiteral("batch_online_missing_var")),
        [this](const QStringList &paths) {
            audio_queue_.add_files(paths);
            update_queue_view();
        }
    );
    pages_->addWidget(wrap_service_page(batch_conversion_));

    metadata_editor_ = new MetadataPage(
        media_,
        placeholder_toggles_.value(QStringLiteral("apply_tags_var")),
        placeholder_toggles_.value(QStringLiteral("apply_art_var"))
    );
    pages_->addWidget(wrap_service_page(metadata_editor_));

    auto *sidebar = new QWidget();
    sidebar->setObjectName(QStringLiteral("sidebar"));
    sidebar->setFixedWidth(190);
    auto *sidebar_layout = new QVBoxLayout(sidebar);
    sidebar_layout->setContentsMargins(0, 0, 0, 0);
    sidebar_layout->setSpacing(0);
    sidebar_layout->addWidget(navigation_);
    auto *note = new QLabel(QStringLiteral(
        "Native C11/C++23 build\nPlayback, direct CD, CTDB verify/repair, conversion, metadata copy and diagnostics are connected."
    ));
    note->setObjectName(QStringLiteral("previewNote"));
    note->setWordWrap(true);
    sidebar_layout->addWidget(note);
    body->addWidget(sidebar);
    body->addWidget(pages_, 1);
    shell->addLayout(body, 1);

    /* 4. Optional Pinned Cross-Tab Diagnostics Bar + Bottom Transport */
    shared_diagnostics_bar_ = new QLabel();
    shared_diagnostics_bar_->setObjectName(QStringLiteral("terminal"));
    shared_diagnostics_bar_->setAccessibleName(QStringLiteral("Pinned diagnostics bar"));
    shared_diagnostics_bar_->setTextFormat(Qt::PlainText);
    shared_diagnostics_bar_->setWordWrap(true);
    shared_diagnostics_bar_->setVisible(false);
    shell->addWidget(shared_diagnostics_bar_);

    shell->addWidget(build_transport(false));

    connect(navigation_, &QListWidget::currentRowChanged, this, &PreviewWindow::select_page_index);
    connect(queue_list_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        media_->play_index(queue_list_->row(item));
    });
    connect(queue_list_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0) {
            last_selected_queue_row_ = row;
            if (!media_->has_loaded_track()) refresh_playback();
        }
    });
    connect(queue_table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        media_->play_index(row);
    });
    connect(queue_table_, &QTableWidget::itemSelectionChanged, this, [this]() {
        const auto rows = queue_table_->selectionModel() ? queue_table_->selectionModel()->selectedRows() : QModelIndexList{};
        if (!rows.isEmpty()) {
            last_selected_queue_row_ = rows.first().row();
            if (!media_->has_loaded_track()) refresh_playback();
        }
    });

    statusBar()->showMessage(QStringLiteral("Ready."));
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    connect(QApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this](Qt::ColorScheme) {
        update_theme();
    });
#endif

    navigation_->setCurrentRow(0);
    update_queue_view();
    update_player_layout();
    apply_glass_settings();
    update_theme();
    refresh_player_cd_panel();
    refresh_playback();

    audio_device_monitor_ = new AudioDeviceMonitor(settings_, this);
    connect(audio_device_monitor_, &AudioDeviceMonitor::inventory_changed, this, &PreviewWindow::on_audio_inventory_changed);
    connect(audio_device_monitor_, &AudioDeviceMonitor::device_added, this, &PreviewWindow::on_audio_device_added);
    connect(audio_device_monitor_, &AudioDeviceMonitor::failed, this, &PreviewWindow::report_media_status);
    audio_device_monitor_->start();
}

PreviewWindow::~PreviewWindow() {
    destroying_ = true;
    set_active_studio_settings(nullptr);
    appearance_dialogs_.clear();
    if (disc_page_ && disc_page_->monitor_timer()) {
        disc_page_->monitor_timer()->stop();
    }
    if (audio_device_monitor_) {
        audio_device_monitor_->disconnect();
        audio_device_monitor_->stop();
    }
    if (media_) {
        media_->disconnect();
        media_->shutdown();
    }
#ifdef _WIN32
    if (win_media_) {
        win_media_->close();
    }
#endif
    if (system_info_worker_) {
        QThread *w = system_info_worker_;
        system_info_worker_ = nullptr;
        w->disconnect();
        w->wait();
        delete w;
    }
}

bool PreviewWindow::is_dark_theme() const {
    const QString pref = theme_combo_ ? theme_combo_->currentData().toString() : QStringLiteral("system");
    if (pref == QStringLiteral("system")) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        return QApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
#else
        return QApplication::palette().color(QPalette::Window).lightness() < 128;
#endif
    }
    return pref == QStringLiteral("dark");
}

void PreviewWindow::register_appearance_dialog(QWidget *dialog) {
    if (!dialog || destroying_) return;
    if (wayland_opacity_) {
        dialog->setAttribute(Qt::WA_TranslucentBackground);
        dialog->setAttribute(Qt::WA_StyledBackground);
        auto *fx = new QGraphicsOpacityEffect(dialog);
        dialog->setGraphicsEffect(fx);
        if (auto *ad = qobject_cast<AppearanceDialog *>(dialog)) ad->opacity_effect = fx;
        if (auto *mb = qobject_cast<AppearanceMessageBox *>(dialog)) mb->opacity_effect = fx;
    }
    appearance_dialogs_.emplace_back(dialog);
    if (glass_checkbox_) {
        apply_dialog_appearance(dialog);
    }
}

void PreviewWindow::apply_dialog_appearance(QWidget *dialog) {
    if (!dialog || !glass_checkbox_ || !opacity_slider_) return;
    const bool enabled = opacity_supported_ && glass_checkbox_->isChecked();
    const qreal op = enabled ? (opacity_slider_->value() / 100.0) : 1.0;

    QGraphicsOpacityEffect *fx = nullptr;
    if (auto *ad = qobject_cast<AppearanceDialog *>(dialog)) fx = ad->opacity_effect;
    else if (auto *mb = qobject_cast<AppearanceMessageBox *>(dialog)) fx = mb->opacity_effect;

    if (fx) {
        fx->setOpacity(op);
        fx->setEnabled(enabled && op < 1.0);
    } else if (opacity_supported_) {
        dialog->setWindowOpacity(op);
    }
    if (dialog->isVisible()) {
        std::optional<bool> mica = mica_supported_ ? std::optional<bool>(mica_checkbox_->isChecked()) : std::nullopt;
        const QString err = apply_native_window_style(dialog, is_dark_theme(), mica);
        if (!err.isEmpty() && mica_status_) {
            mica_status_->setText(err);
        }
    }
}

QToolButton *PreviewWindow::make_mode_button(const QString &text, const QString &obj_name, const std::function<void()> &cb) {
    auto *btn = new QToolButton();
    btn->setObjectName(obj_name);
    btn->setText(text);
    btn->setAccessibleName(text);
    connect(btn, &QToolButton::clicked, this, [cb]() {
        if (cb) cb();
    });
    return btn;
}

QWidget *PreviewWindow::build_player_page() {
    auto *scroll = new QScrollArea();
    scroll->setWidgetResizable(true);
    scroll->setObjectName(QStringLiteral("playerScroll"));

    player_glass_ = new GlassBackground();
    player_columns_ = new QBoxLayout(QBoxLayout::LeftToRight, player_glass_);
    player_columns_->setContentsMargins(16, 16, 16, 16);
    player_columns_->setSpacing(14);

    /* Left column: Music player stage + CD playback + Visualizer */
    player_main_ = new QWidget();
    auto *main_layout = new QVBoxLayout(player_main_);
    main_layout->setContentsMargins(0, 0, 0, 0);
    main_layout->setSpacing(14);
    main_layout->addWidget(make_heading(QStringLiteral("Music player"), QStringLiteral("A place for your music collection")));

    auto *stage = new QFrame();
    stage->setObjectName(QStringLiteral("stage"));
    stage->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
    auto *stage_layout = new QHBoxLayout(stage);
    stage_layout->setContentsMargins(16, 16, 16, 16);

    auto *album_art = new AlbumArt(144);
    player_glass_->set_artwork(album_art->artwork);
    stage_layout->addWidget(album_art, 0, Qt::AlignTop);

    auto *details = new QVBoxLayout();
    auto *title = new QLabel(QStringLiteral("No track loaded"));
    title->setObjectName(QStringLiteral("currentTrack"));
    title->setTextFormat(Qt::PlainText);
    title->setWordWrap(true);
    details->addWidget(title);

    auto *artist = new QLabel();
    artist->setObjectName(QStringLiteral("currentArtist"));
    artist->setTextFormat(Qt::PlainText);
    artist->setWordWrap(true);
    details->addWidget(artist);

    audio_format_ = new QLabel(QStringLiteral("Select a queued track to play"));
    audio_format_->setTextFormat(Qt::PlainText);
    audio_format_->setWordWrap(true);
    details->addWidget(audio_format_);

    audio_metrics_ = new QLabel();
    audio_metrics_->setTextFormat(Qt::PlainText);
    audio_metrics_->setWordWrap(true);
    audio_metrics_->setObjectName(QStringLiteral("audioMetrics"));
    details->addWidget(audio_metrics_);

    auto *audio_actions = new QHBoxLayout();
    auto *add_files_btn = new QPushButton(QStringLiteral("Add audio files"));
    add_files_btn->setObjectName(QStringLiteral("addAudioFiles"));
    connect(add_files_btn, &QPushButton::clicked, this, &PreviewWindow::add_audio_files);
    audio_actions->addWidget(add_files_btn);

    auto *add_folder_btn = new QPushButton(QStringLiteral("Add folder"));
    add_folder_btn->setObjectName(QStringLiteral("addAudioFolder"));
    connect(add_folder_btn, &QPushButton::clicked, this, &PreviewWindow::add_audio_folder);
    audio_actions->addWidget(add_folder_btn);

    auto *artwork_btn = new QPushButton(QStringLiteral("Artwork && tags"));
    artwork_btn->setObjectName(QStringLiteral("openArtworkTags"));
    artwork_btn->setToolTip(QStringLiteral("Open the Metadata editor for the current or selected .7ZLAF file"));
    connect(artwork_btn, &QPushButton::clicked, this, &PreviewWindow::open_artwork_and_tags);
    audio_actions->addWidget(artwork_btn);
    audio_actions->addStretch();

    details->addLayout(audio_actions);
    details->addStretch();
    stage_layout->addLayout(details, 1);
    main_layout->addWidget(stage);

    /* CD Playback Panel */
    auto [cd_panel, cd_panel_layout] = make_panel();
    auto *cd_header = new QHBoxLayout();
    auto *cd_title = new QLabel(QStringLiteral("CD playback"));
    cd_title->setObjectName(QStringLiteral("sectionTitle"));
    cd_header->addWidget(cd_title);
    cd_header->addStretch();
    cd_header->addWidget(new QLabel(QStringLiteral("Settings > Playback > CD playback")));
    cd_panel_layout->addLayout(cd_header);

    auto *cd_body = new QHBoxLayout();
    player_cd_art_ = new QLabel();
    player_cd_art_->setObjectName(QStringLiteral("playerCdArt"));
    player_cd_art_->setFixedSize(56, 56);
    player_cd_art_->setAlignment(Qt::AlignCenter);
    cd_body->addWidget(player_cd_art_, 0, Qt::AlignTop);

    auto *cd_info_col = new QVBoxLayout();
    player_cd_status_ = new QLabel(QStringLiteral("No audio CD loaded."));
    player_cd_status_->setObjectName(QStringLiteral("playerCdStatus"));
    player_cd_status_->setTextFormat(Qt::PlainText);
    player_cd_status_->setWordWrap(true);
    cd_info_col->addWidget(player_cd_status_);

    auto *cd_controls = new QHBoxLayout();
    player_cd_drives_ = new QComboBox();
    player_cd_drives_->setObjectName(QStringLiteral("playerCdDrive"));
    connect(player_cd_drives_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (!disc_page_) return;
        const QString dev = player_cd_drives_->currentText();
        if (!dev.isEmpty() && disc_page_->drives_combo()->currentText() != dev) {
            disc_page_->select_drive(dev);
        }
    });
    cd_controls->addWidget(player_cd_drives_, 1);

    struct CdBtnSpec { QString text; QString obj; std::function<void()> cb; };
    const std::vector<CdBtnSpec> cd_specs = {
        {QStringLiteral("Refresh drives"), QStringLiteral("refreshPlayerCdDrives"), [this]() { if (disc_page_) disc_page_->refresh_drives(); }},
        {QStringLiteral("Load CD"), QStringLiteral("loadCdToQueue"), [this]() { if (disc_page_) disc_page_->load_or_play_from_player(false); }},
        {QStringLiteral("Play CD"), QStringLiteral("playCdNow"), [this]() { if (disc_page_) disc_page_->load_or_play_from_player(true); }},
        {QStringLiteral("Eject"), QStringLiteral("ejectPlayerCd"), [this]() { if (disc_page_) disc_page_->eject(); }}
    };
    for (const auto &sp : cd_specs) {
        auto *b = new QPushButton(sp.text);
        b->setObjectName(sp.obj);
        connect(b, &QPushButton::clicked, this, sp.cb);
        cd_controls->addWidget(b);
        player_cd_buttons_.push_back(b);
    }
    cd_info_col->addLayout(cd_controls);
    cd_body->addLayout(cd_info_col, 1);
    cd_panel_layout->addLayout(cd_body);
    main_layout->addWidget(cd_panel);

    /* Visualizer Panel */
    auto [vis_box, vis_layout] = make_panel();
    auto *vis_lbl = new QLabel(QStringLiteral("Visualizer"));
    vis_lbl->setObjectName(QStringLiteral("sectionTitle"));
    vis_layout->addWidget(vis_lbl);
    main_spectrum_ = new SpectrumPreview();
    vis_layout->addWidget(main_spectrum_);
    main_layout->addWidget(vis_box);
    main_layout->addStretch();

    /* Right column: Now Playing / Play Queue + Output + 10-Band Equalizer + Activity */
    player_inspector_ = new QWidget();
    player_inspector_->setObjectName(QStringLiteral("playerInspector"));
    auto *inspector = new QVBoxLayout(player_inspector_);
    inspector->setContentsMargins(0, 0, 0, 0);
    inspector->setSpacing(14);

    auto [q_panel, q_layout] = make_panel();
    auto *np_title = new QLabel(QStringLiteral("Now playing"));
    np_title->setObjectName(QStringLiteral("sectionTitle"));
    q_layout->addWidget(np_title);
    auto *np_val = new QLabel(QStringLiteral("No track loaded"));
    np_val->setObjectName(QStringLiteral("currentTrack"));
    np_val->setTextFormat(Qt::PlainText);
    np_val->setWordWrap(true);
    q_layout->addWidget(np_val);

    auto *pq_title = new QLabel(QStringLiteral("Play queue"));
    pq_title->setObjectName(QStringLiteral("sectionTitle"));
    q_layout->addWidget(pq_title);
    queue_list_ = new QListWidget();
    queue_list_->setObjectName(QStringLiteral("playerQueue"));
    queue_list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    q_layout->addWidget(queue_list_);

    auto *q_footer = new QHBoxLayout();
    queue_count_ = new QLabel(QStringLiteral("0 queued tracks"));
    q_footer->addWidget(queue_count_);
    q_footer->addStretch();
    clear_player_queue_button_ = new QPushButton(QStringLiteral("Clear queue"));
    clear_player_queue_button_->setObjectName(QStringLiteral("clearPlayerQueue"));
    clear_player_queue_button_->setEnabled(false);
    connect(clear_player_queue_button_, &QPushButton::clicked, this, &PreviewWindow::clear_queue);
    q_footer->addWidget(clear_player_queue_button_);
    q_layout->addLayout(q_footer);
    inspector->addWidget(q_panel);

    auto [out_panel, out_layout] = make_panel();
    auto *out_title = new QLabel(QStringLiteral("Output"));
    out_title->setObjectName(QStringLiteral("sectionTitle"));
    out_layout->addWidget(out_title);
    output_status_ = new QLabel(media_->last_output_status());
    output_status_->setObjectName(QStringLiteral("audioOutputStatus"));
    output_status_->setTextFormat(Qt::PlainText);
    output_status_->setWordWrap(true);
    out_layout->addWidget(output_status_);
    out_layout->addWidget(new QLabel(QStringLiteral("Output selection: Settings > Playback")));
    inspector->addWidget(out_panel);

    auto [eq_panel, eq_layout] = make_panel();
    auto *eq_title = new QLabel(QStringLiteral("Equalizer"));
    eq_title->setObjectName(QStringLiteral("sectionTitle"));
    eq_layout->addWidget(eq_title);
    auto *eq_note = new QLabel(QStringLiteral("Shared output only; bypassed in bit-perfect and direct CD DSP-bypass modes."));
    eq_note->setWordWrap(true);
    eq_layout->addWidget(eq_note);

    auto *bands_row = new QHBoxLayout();
    static constexpr std::array<int, 10> kFreqs = {31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
    for (int i = 0; i < 10; ++i) {
        const int f = kFreqs[static_cast<size_t>(i)];
        auto *col = new QVBoxLayout();
        auto *slider = new QSlider(Qt::Vertical);
        slider->setRange(-12, 12);
        slider->setValue(settings_->value(QStringLiteral("audio/eq_band_%1").arg(i), 0).toInt());
        slider->setAccessibleName(QStringLiteral("Equalizer %1 Hz gain in dB").arg(f));
        slider->setToolTip(QStringLiteral("%1 Hz").arg(f));
        connect(slider, &QSlider::valueChanged, this, [this](int) { apply_equalizer(); });
        col->addWidget(slider, 0, Qt::AlignHCenter);
        auto *flbl = new QLabel(f >= 1000 ? QStringLiteral("%1k").arg(f / 1000) : QString::number(f));
        flbl->setAlignment(Qt::AlignHCenter);
        col->addWidget(flbl);
        bands_row->addLayout(col);
        eq_sliders_.push_back(slider);
    }
    eq_layout->addLayout(bands_row);
    apply_equalizer();
    inspector->addWidget(eq_panel);

    auto [act_panel, act_layout] = make_panel();
    auto *act_title = new QLabel(QStringLiteral("Activity"));
    act_title->setObjectName(QStringLiteral("sectionTitle"));
    act_layout->addWidget(act_title);
    activity_ = new QLabel(QStringLiteral("Ready. Add audio files, then double-click a queued track to play."));
    activity_->setObjectName(QStringLiteral("terminal"));
    activity_->setTextFormat(Qt::PlainText);
    activity_->setWordWrap(true);
    act_layout->addWidget(activity_);
    inspector->addWidget(act_panel);
    inspector->addStretch();

    player_columns_->addWidget(player_main_, 1);
    player_columns_->addWidget(player_inspector_);
    scroll->setWidget(player_glass_);
    return scroll;
}

QWidget *PreviewWindow::build_queue_page() {
    auto *bg = new GlassBackground();
    auto *layout = new QVBoxLayout(bg);
    layout->setContentsMargins(20, 20, 20, 20);
    layout->setSpacing(14);
    layout->addWidget(make_heading(QStringLiteral("Play queue"), QStringLiteral("Double-click a track to play")));

    auto [box, box_layout] = make_panel();
    queue_table_ = make_table({QStringLiteral("#"), QStringLiteral("File"), QStringLiteral("Artist"), QStringLiteral("Length")});
    queue_table_->setObjectName(QStringLiteral("queueTable"));
    queue_table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    /* Stretch File; keep # / Length compact so Length does not eat leftover width. */
    if (auto *hdr = queue_table_->horizontalHeader()) {
        hdr->setStretchLastSection(false);
        hdr->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        hdr->setSectionResizeMode(1, QHeaderView::Stretch);
        hdr->setSectionResizeMode(2, QHeaderView::Interactive);
        hdr->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    }
    box_layout->addWidget(queue_table_);

    auto *row = new QHBoxLayout();
    auto *rem_btn = new QPushButton(QStringLiteral("Remove"));
    rem_btn->setObjectName(QStringLiteral("removeQueueTracks"));
    connect(rem_btn, &QPushButton::clicked, this, &PreviewWindow::remove_queue_tracks);
    row->addWidget(rem_btn);

    auto *clr_btn = new QPushButton(QStringLiteral("Clear queue"));
    clr_btn->setObjectName(QStringLiteral("clearQueue"));
    connect(clr_btn, &QPushButton::clicked, this, &PreviewWindow::clear_queue);
    row->addWidget(clr_btn);
    row->addStretch();

    box_layout->addLayout(row);
    layout->addWidget(box, 1);
    return bg;
}

QWidget *PreviewWindow::wrap_service_page(QWidget *content) {
    auto *scroll = new QScrollArea();
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *bg = new GlassBackground();
    auto *layout = new QVBoxLayout(bg);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->addWidget(content);
    scroll->setWidget(bg);
    return scroll;
}

QFrame *PreviewWindow::build_transport(bool compact) {
    auto *frame = new QFrame();
    frame->setObjectName(QStringLiteral("transport"));
    frame->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *layout = new QVBoxLayout(frame);
    if (!compact) {
        layout->setSizeConstraint(QLayout::SetMinimumSize);
    }
    layout->setContentsMargins(8, 3, 8, 3);

    TransportControls tc;
    tc.compact = compact;

    tc.progress = new QSlider(Qt::Horizontal);
    tc.progress->setRange(0, 1);
    tc.progress->setAccessibleName(QStringLiteral("Playback position"));
    connect(tc.progress, &QSlider::valueChanged, this, [this](int val) {
        if (!seeking_guard_) media_->seek_seconds(val);
    });
    layout->addWidget(tc.progress);

    auto *meta_row = new QHBoxLayout();
    if (!compact) {
        tc.track_label = new QLabel(QStringLiteral("No track loaded"));
        tc.track_label->setObjectName(QStringLiteral("currentTrack"));
        tc.track_label->setTextFormat(Qt::PlainText);
        tc.track_label->setProperty("singleLine", true);
        tc.track_label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        meta_row->addWidget(tc.track_label, 1);
        layout->addLayout(meta_row);
    }

    auto *row = new QHBoxLayout();
    layout->addLayout(row);
    row->addStretch();

    tc.shuffle = new QToolButton();
    tc.shuffle->setObjectName(QStringLiteral("shuffleMode"));
    tc.shuffle->setCheckable(true);
    tc.shuffle->setText(compact ? QStringLiteral("\u21C4") : QStringLiteral("Shuffle: Off"));
    connect(tc.shuffle, &QToolButton::clicked, media_, &MediaController::toggle_shuffle);

    tc.loop = new QToolButton();
    tc.loop->setObjectName(QStringLiteral("loopMode"));
    tc.loop->setCheckable(true);
    tc.loop->setText(compact ? QStringLiteral("\u21BB Off") : QStringLiteral("Loop: Off"));
    connect(tc.loop, &QToolButton::clicked, media_, &MediaController::cycle_loop_mode);

    tc.time = new QLabel(QStringLiteral("0:00 / 0:00"));
    if (compact) {
        tc.time->setAlignment(Qt::AlignCenter);
        tc.time->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        tc.shuffle->setFixedWidth(40);
        tc.loop->setFixedWidth(56);
        auto *cmeta = new QHBoxLayout();
        cmeta->setContentsMargins(0, 0, 0, 0);
        cmeta->setSpacing(0);
        cmeta->addWidget(tc.shuffle);
        cmeta->addWidget(tc.time, 1);
        cmeta->addWidget(tc.loop);
        layout->insertLayout(1, cmeta);
    } else {
        meta_row->addWidget(tc.time);
        row->addWidget(tc.shuffle);
    }

    auto make_ctrl = [&](const QString &glyph, bool is_play, const QString &acc, const std::function<void()> &cb) {
        auto *b = new QPushButton(glyph);
        b->setObjectName(is_play ? QStringLiteral("play") : QStringLiteral("mediaControl"));
        const int side = is_play ? 44 : 36;
        b->setFixedSize(side, side);
        b->setAccessibleName(acc);
        connect(b, &QPushButton::clicked, this, [cb]() { if (cb) cb(); });
        row->addWidget(b);
        return b;
    };

    tc.previous = make_ctrl(QStringLiteral("\u25C0\u25C0"), false, QStringLiteral("Previous track"), [this]() { media_->skip(-1); });
    tc.play = make_ctrl(QStringLiteral("\u25B6"), true, QStringLiteral("Play"), [this]() {
        if (!media_->is_playing() && !media_->is_paused() && !media_->has_loaded_track() && !audio_queue_.items.empty()) {
            const int pick = (last_selected_queue_row_ >= 0 && last_selected_queue_row_ < static_cast<int>(audio_queue_.items.size()))
                                 ? last_selected_queue_row_
                                 : 0;
            media_->play_index(pick);
        } else {
            media_->toggle_play_pause();
        }
    });
    tc.stop = make_ctrl(QStringLiteral("\u25A0"), false, QStringLiteral("Stop"), [this]() { media_->stop(); });
    tc.next = make_ctrl(QStringLiteral("\u25B6\u25B6"), false, QStringLiteral("Next track"), [this]() { media_->skip(1); });

    if (!compact) {
        row->addWidget(tc.loop);
    }
    row->addStretch();
    if (!compact) {
        row->addWidget(new QLabel(QStringLiteral("Volume")));
        tc.volume = new QSlider(Qt::Horizontal);
        tc.volume->setRange(0, 100);
        tc.volume->setValue(70);
        tc.volume->setFixedWidth(100);
        connect(tc.volume, &QSlider::valueChanged, media_, &MediaController::set_volume_percent);
        row->addWidget(tc.volume);
    }

    transports_.push_back(tc);
    return frame;
}

PortraitMiniPlayer *PreviewWindow::create_mini_player() {
    auto *dialog = new PortraitMiniPlayer(this, this);
    dialog->setObjectName(QStringLiteral("miniPlayer"));
    dialog->setWindowTitle(QStringLiteral("7ZLAF Studio - Mini player"));
    dialog->setFocusPolicy(Qt::StrongFocus);
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(8);
    layout->addWidget(new MiniAlbumArt(), 0, Qt::AlignHCenter);

    for (const char *name : {"currentTrack", "currentArtist"}) {
        auto *lbl = new QLabel(std::strcmp(name, "currentTrack") == 0 ? QStringLiteral("No track loaded") : QString());
        lbl->setObjectName(QString::fromLatin1(name));
        lbl->setTextFormat(Qt::PlainText);
        lbl->setWordWrap(true);
        lbl->setAlignment(Qt::AlignCenter);
        lbl->setMaximumHeight(44);
        layout->addWidget(lbl);
    }
    layout->addStretch();
    layout->addWidget(build_transport(true));

    auto *footer = new QHBoxLayout();
    footer->addWidget(make_mode_button(QStringLiteral("Full screen"), QStringLiteral("miniFullScreen"), [this]() { open_full_screen(); }));
    footer->addStretch();
    footer->addWidget(make_mode_button(QStringLiteral("Close"), QStringLiteral("closeMiniPlayer"), [dialog]() { dialog->close(); }));
    layout->addLayout(footer);
    return dialog;
}

AppearanceDialog *PreviewWindow::create_full_screen_player() {
    auto *dialog = new AppearanceDialog(this, this, Qt::Window | Qt::FramelessWindowHint);
    dialog->setObjectName(QStringLiteral("fullScreenPlayer"));
    dialog->setWindowTitle(QStringLiteral("7ZLAF Studio - Full-screen playback preview"));
    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(16, 16, 16, 16);

    auto *header = new QHBoxLayout();
    auto *title = new QLabel(QStringLiteral("Now playing"));
    title->setObjectName(QStringLiteral("title"));
    header->addWidget(title);
    header->addStretch();
    header->addWidget(make_mode_button(QStringLiteral("Mini player"), QStringLiteral("fullScreenMiniPlayer"), [this]() { open_mini_player(); }));
    header->addWidget(make_mode_button(QStringLiteral("Exit full screen"), QStringLiteral("exitFullScreen"), [dialog]() { dialog->close(); }));
    layout->addLayout(header);

    full_screen_glass_ = new GlassBackground();
    full_screen_glass_->setObjectName(QStringLiteral("fullScreenBackground"));
    auto *stage_layout = new QVBoxLayout(full_screen_glass_);
    stage_layout->setContentsMargins(20, 20, 20, 20);
    stage_layout->addStretch();

    auto *art = new AlbumArt(264);
    full_screen_glass_->set_artwork(art->artwork);
    stage_layout->addWidget(art, 0, Qt::AlignHCenter);

    auto *track = new QLabel(QStringLiteral("No track loaded"));
    track->setObjectName(QStringLiteral("currentTrack"));
    track->setTextFormat(Qt::PlainText);
    track->setAlignment(Qt::AlignCenter);
    track->setStyleSheet(QStringLiteral("font-size: 24px; font-weight: 600;"));
    track->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    stage_layout->addWidget(track);

    auto *artist = new QLabel();
    artist->setObjectName(QStringLiteral("currentArtist"));
    artist->setTextFormat(Qt::PlainText);
    artist->setAlignment(Qt::AlignCenter);
    stage_layout->addWidget(artist);

    full_screen_spectrum_ = new SpectrumPreview();
    full_screen_spectrum_->setMaximumSize(640, 126);
    auto *vis_row = new QHBoxLayout();
    vis_row->setContentsMargins(0, 0, 0, 0);
    vis_row->addStretch(1);
    vis_row->addWidget(full_screen_spectrum_, 4);
    vis_row->addStretch(1);
    stage_layout->addLayout(vis_row);

    auto *notice = new QLabel(QStringLiteral("Shared playback and artwork with the main player"));
    notice->setAlignment(Qt::AlignCenter);
    notice->setWordWrap(true);
    stage_layout->addWidget(notice);
    stage_layout->addStretch();

    auto *scroll = new QScrollArea();
    scroll->setObjectName(QStringLiteral("fullScreenStageScroll"));
    scroll->setWidgetResizable(true);
    scroll->setWidget(full_screen_glass_);
    layout->addWidget(scroll, 1);
    layout->addWidget(build_transport(false));
    connect(dialog, &QDialog::finished, this, [this]() { update_spectrum_processing_demand(); });
    return dialog;
}

void PreviewWindow::open_mini_player() {
    if (full_screen_player_) full_screen_player_->close();
    mini_player_->showNormal();
    mini_player_->raise();
    mini_player_->activateWindow();
    mini_player_->setFocus();
    update_spectrum_processing_demand();
}

void PreviewWindow::open_full_screen() {
    if (mini_player_) mini_player_->close();
    if (QScreen *scr = screen()) {
        full_screen_player_->setScreen(scr);
    }
    full_screen_player_->showFullScreen();
    full_screen_player_->raise();
    full_screen_player_->activateWindow();
    update_spectrum_processing_demand();
}

void PreviewWindow::update_spectrum_processing_demand() {
    if (!media_) return;
    bool want = false;
    if (navigation_ && navigation_->currentRow() == 0 && main_spectrum_ && main_spectrum_->isVisible()) {
        want = true;
    }
    if (full_screen_player_ && full_screen_player_->isVisible() && full_screen_spectrum_ && full_screen_spectrum_->isVisible()) {
        want = true;
    }
    media_->set_spectrum_visualizer_wanted(want);
}

QVBoxLayout *PreviewWindow::create_settings_tab(const QString &title) {
    auto *scroll = new QScrollArea(settings_tabs_);
    scroll->setObjectName(QStringLiteral("settingsScroll"));
    scroll->setWidgetResizable(true);
    auto *content = new QWidget();
    content->setObjectName(QStringLiteral("settingsContent"));
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(10);
    scroll->setWidget(content);
    settings_tabs_->addTab(scroll, title);
    return layout;
}

QToolButton *PreviewWindow::create_settings_button() {
    auto *button = new QToolButton(this);
    button->setObjectName(QStringLiteral("appearanceSettings"));
    button->setText(QStringLiteral("Settings"));
    button->setToolTip(QStringLiteral("Application, audio output, CD ripper, appearance and diagnostics settings"));

    settings_dialog_ = new AppearanceDialog(this, this);
    settings_dialog_->setObjectName(QStringLiteral("appearanceDialog"));
    settings_dialog_->setWindowTitle(QStringLiteral("7ZLAF Studio - Settings"));
    settings_dialog_->setMinimumWidth(420);
    settings_dialog_->resize(680, 660);
    auto *dialog_layout = new QVBoxLayout(settings_dialog_);

    runtime_info_ = new QLabel(
        QStringLiteral("%1\nQt %2 | %3\nDisplay backend: %4")
            .arg(QString::fromLatin1(kPreviewVersion),
                 QString::fromLatin1(qVersion()),
                 QSysInfo::prettyProductName(),
                 QApplication::platformName()),
        settings_dialog_
    );
    runtime_info_->setObjectName(QStringLiteral("runtimeInfo"));
    runtime_info_->setWordWrap(true);
    runtime_info_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    dialog_layout->addWidget(runtime_info_);

    auto *pnotice = new QLabel(QStringLiteral(
        "Settings persist locally across sessions. Bit-perfect hardware output requires exclusive WASAPI or direct ALSA hw access; "
        "direct CD DSP bypass alone still routes through the OS mixer when shared output is selected."
    ));
    pnotice->setObjectName(QStringLiteral("placeholderNotice"));
    pnotice->setWordWrap(true);
    dialog_layout->addWidget(pnotice);

    settings_tabs_ = new WrappingSettingsTabs(settings_dialog_);
    settings_tabs_->setObjectName(QStringLiteral("settingsTabs"));
    settings_tabs_->setAccessibleName(QStringLiteral("Settings categories"));
    dialog_layout->addWidget(settings_tabs_, 1);

    /* Tab 0: Appearance */
    QVBoxLayout *app_layout = create_settings_tab(QStringLiteral("Appearance"));
    app_layout->addWidget(new QLabel(QStringLiteral("Color theme"), settings_dialog_));
    theme_combo_ = new QComboBox(settings_dialog_);
    theme_combo_->setObjectName(QStringLiteral("colorTheme"));
    theme_combo_->addItem(QStringLiteral("Use system setting"), QStringLiteral("system"));
    theme_combo_->addItem(QStringLiteral("Light"), QStringLiteral("light"));
    theme_combo_->addItem(QStringLiteral("Dark"), QStringLiteral("dark"));
    const QString saved_theme = settings_->value(QStringLiteral("appearance/theme"), QStringLiteral("system")).toString();
    const int tidx = theme_combo_->findData(saved_theme);
    theme_combo_->setCurrentIndex(tidx >= 0 ? tidx : 0);
    app_layout->addWidget(theme_combo_);

    mica_checkbox_ = new QCheckBox(QStringLiteral("Windows Mica window frame"), settings_dialog_);
    mica_checkbox_->setObjectName(QStringLiteral("micaEnabled"));
    mica_checkbox_->setChecked(settings_->value(QStringLiteral("appearance/mica"), true).toBool());
    mica_checkbox_->setEnabled(mica_supported_);
    app_layout->addWidget(mica_checkbox_);

    mica_status_ = new QLabel(settings_dialog_);
    mica_status_->setWordWrap(true);
    app_layout->addWidget(mica_status_);

    glass_checkbox_ = new QCheckBox(QStringLiteral("Transparent window (Aero alpha)"), settings_dialog_);
    glass_checkbox_->setObjectName(QStringLiteral("glassEnabled"));
    glass_checkbox_->setChecked(settings_->value(QStringLiteral("glass/enabled"), false).toBool());
    glass_checkbox_->setEnabled(opacity_supported_);
    app_layout->addWidget(glass_checkbox_);

    opacity_label_ = new QLabel(settings_dialog_);
    app_layout->addWidget(opacity_label_);
    opacity_slider_ = new QSlider(Qt::Horizontal, settings_dialog_);
    opacity_slider_->setObjectName(QStringLiteral("glassOpacity"));
    opacity_slider_->setRange(60, 100);
    opacity_slider_->setValue(settings_->value(QStringLiteral("glass/opacity"), 94).toInt());
    app_layout->addWidget(opacity_slider_);

    glass_status_ = new QLabel(settings_dialog_);
    glass_status_->setWordWrap(true);
    app_layout->addWidget(glass_status_);

    shaft_checkbox_ = new QCheckBox(QStringLiteral("Windows 7-inspired light shafts"), settings_dialog_);
    shaft_checkbox_->setObjectName(QStringLiteral("lightShaftsEnabled"));
    shaft_checkbox_->setChecked(settings_->value(QStringLiteral("glass/shafts"), true).toBool());
    app_layout->addWidget(shaft_checkbox_);

    shaft_label_ = new QLabel(settings_dialog_);
    app_layout->addWidget(shaft_label_);
    shaft_slider_ = new QSlider(Qt::Horizontal, settings_dialog_);
    shaft_slider_->setObjectName(QStringLiteral("lightShaftStrength"));
    shaft_slider_->setRange(0, 100);
    shaft_slider_->setValue(settings_->value(QStringLiteral("glass/shaft_strength"), 55).toInt());
    app_layout->addWidget(shaft_slider_);

    blur_label_ = new QLabel(settings_dialog_);
    app_layout->addWidget(blur_label_);
    blur_slider_ = new QSlider(Qt::Horizontal, settings_dialog_);
    blur_slider_->setObjectName(QStringLiteral("glassBlur"));
    blur_slider_->setRange(0, 30);
    blur_slider_->setValue(settings_->value(QStringLiteral("glass/blur"), 8).toInt());
    app_layout->addWidget(blur_slider_);

    edge_label_ = new QLabel(settings_dialog_);
    app_layout->addWidget(edge_label_);
    edge_slider_ = new QSlider(Qt::Horizontal, settings_dialog_);
    edge_slider_->setObjectName(QStringLiteral("glassEdges"));
    edge_slider_->setRange(0, 100);
    edge_slider_->setValue(settings_->value(QStringLiteral("glass/edges"), 60).toInt());
    app_layout->addWidget(edge_slider_);

    auto *expl = new QLabel(QStringLiteral(
        "Blur, edge refraction and light shafts affect the simulated page background, not the desktop or controls."
    ), settings_dialog_);
    expl->setWordWrap(true);
    app_layout->addWidget(expl);

    QMap<QString, QVBoxLayout *> cat_layouts;
    cat_layouts.insert(QStringLiteral("Appearance"), app_layout);

    auto *cd_pb_sec = new QFrame();
    cd_pb_sec->setObjectName(QStringLiteral("cdPlaybackSettingsSection"));
    auto *cd_pb_layout = new QVBoxLayout(cd_pb_sec);
    cd_pb_layout->setContentsMargins(0, 8, 0, 0);
    cd_pb_layout->setSpacing(6);
    auto *cd_pb_hdr = new QLabel(QStringLiteral("CD playback"));
    cd_pb_hdr->setObjectName(QStringLiteral("sectionTitle"));
    cd_pb_layout->addWidget(cd_pb_hdr);

    for (const auto &ts : kLegacyToggles) {
        const QString cat = QString::fromLatin1(ts.category);
        const QString key = QString::fromLatin1(ts.key);
        if (!cat_layouts.contains(cat)) {
            cat_layouts.insert(cat, create_settings_tab(cat));
        }
        auto *chk = new QCheckBox(QString::fromLatin1(ts.label));
        chk->setObjectName(key);
        chk->setToolTip(QString::fromLatin1(ts.tooltip));

        QString s_key = QStringLiteral("placeholders/%1").arg(key);
        if (key == QStringLiteral("exclusive_var")) s_key = QStringLiteral("audio/exclusive");
        else if (key == QStringLiteral("eq_on_var")) s_key = QStringLiteral("audio/eq_enabled");
        else if (key == QStringLiteral("cd_use_c2_var")) s_key = QStringLiteral("cd/use_c2");
        else if (key == QStringLiteral("verbose_logging_var")) s_key = QStringLiteral("diagnostics/verbose_logging");
        else if (key == QStringLiteral("export_logs_var")) s_key = QStringLiteral("diagnostics/export_logs");
        else if (key == QStringLiteral("sidecar_cover_art_var") ||
                 key == QStringLiteral("batch_sidecar_cover_art_var") ||
                 key == QStringLiteral("cd_sidecar_cover_art_var")) {
            s_key = QStringLiteral("conversion/sidecar_cover_art");
        }

        chk->setChecked(settings_->value(s_key, ts.default_val).toBool());

        if (key == QStringLiteral("cd_use_c2_var")) {
            connect(chk, &QCheckBox::toggled, this, [this](bool) { save_cd_c2_setting(); });
        } else if (key == QStringLiteral("verbose_logging_var")) {
            connect(chk, &QCheckBox::toggled, this, [this](bool on) {
                settings_->setValue(QStringLiteral("diagnostics/verbose_logging"), on);
                if (on) {
                    diagnostics_banner_emitted_ = false;
                    emit_diagnostics_environment_banner();
                }
                refresh_diagnostics_views();
            });
        } else if (key == QStringLiteral("export_logs_var")) {
            connect(chk, &QCheckBox::toggled, this, [this](bool on) {
                settings_->setValue(QStringLiteral("diagnostics/export_logs"), on);
                if (on) {
                    bool fallback = false;
                    diagnostics_export_dir_ = resolve_zlaf_logs_dir(&fallback);
                    append_diagnostic(
                        QStringLiteral("player"),
                        fallback
                            ? QStringLiteral("Auto-export logs enabled (install dir not writable; using %1).").arg(diagnostics_export_dir_)
                            : QStringLiteral("Auto-export logs enabled (%1).").arg(diagnostics_export_dir_)
                    );
                }
            });
        } else if (key == QStringLiteral("sidecar_cover_art_var") ||
                   key == QStringLiteral("batch_sidecar_cover_art_var") ||
                   key == QStringLiteral("cd_sidecar_cover_art_var")) {
            connect(chk, &QCheckBox::toggled, this, [this, key](bool on) {
                settings_->setValue(QStringLiteral("conversion/sidecar_cover_art"), on);
                /* Keep the three surface toggles synchronized. */
                for (const char *k : {"sidecar_cover_art_var", "batch_sidecar_cover_art_var", "cd_sidecar_cover_art_var"}) {
                    if (auto *peer = placeholder_toggles_.value(QString::fromLatin1(k))) {
                        if (peer->objectName() == key) continue;
                        QSignalBlocker b(peer);
                        peer->setChecked(on);
                    }
                }
                save_placeholder_settings();
            });
        } else if (key != QStringLiteral("exclusive_var") && key != QStringLiteral("eq_on_var")) {
            connect(chk, &QCheckBox::toggled, this, [this](bool) { save_placeholder_settings(); });
        }
        if (key == QStringLiteral("aero_theme_var") || key == QStringLiteral("aero_art_bg_var") || key == QStringLiteral("aero_fx_var")) {
            connect(chk, &QCheckBox::toggled, this, [this](bool) { save_glass_settings(); });
        } else if (key == QStringLiteral("cd_bitperfect_var")) {
            connect(chk, &QCheckBox::toggled, this, [this](bool checked) {
                media_->set_cd_playback_options(media_->cd_use_c2(), checked);
            });
        } else if (key.startsWith(QStringLiteral("terminal_"))) {
            connect(chk, &QCheckBox::toggled, this, [this](bool) { refresh_diagnostics_views(); });
        }

        if (key == QStringLiteral("cd_auto_load_var") || key == QStringLiteral("cd_bitperfect_var")) {
            cd_pb_layout->addWidget(chk);
        } else {
            cat_layouts[cat]->addWidget(chk);
        }
        placeholder_toggles_.insert(key, chk);
    }

    cd_auto_metadata_checkbox_ = new QCheckBox(QStringLiteral("Automatically look up CD metadata and cover art online"));
    cd_auto_metadata_checkbox_->setObjectName(QStringLiteral("cdAutoMetadata"));
    cd_auto_metadata_checkbox_->setToolTip(QStringLiteral(
        "When an audio CD is scanned or auto-detected, send only the disc table of contents (never audio) "
        "to online providers to populate track titles, artist, album, year, and cover art for player and ripper."
    ));
    cd_auto_metadata_checkbox_->setChecked(settings_->value(QStringLiteral("cd/auto_online_metadata"), true).toBool());

    cd_playback_auto_metadata_checkbox_ = new QCheckBox(QStringLiteral("Automatically look up CD metadata and cover art online"));
    cd_playback_auto_metadata_checkbox_->setObjectName(QStringLiteral("cdPlaybackAutoMetadata"));
    cd_playback_auto_metadata_checkbox_->setToolTip(cd_auto_metadata_checkbox_->toolTip());
    cd_playback_auto_metadata_checkbox_->setChecked(cd_auto_metadata_checkbox_->isChecked());

    connect(cd_auto_metadata_checkbox_, &QCheckBox::toggled, this, [this](bool checked) {
        QSignalBlocker b(cd_playback_auto_metadata_checkbox_);
        cd_playback_auto_metadata_checkbox_->setChecked(checked);
        save_cd_auto_metadata_setting();
    });
    connect(cd_playback_auto_metadata_checkbox_, &QCheckBox::toggled, this, [this](bool checked) {
        cd_auto_metadata_checkbox_->setChecked(checked);
    });
    cd_pb_layout->addWidget(cd_playback_auto_metadata_checkbox_);

    cd_playback_c2_checkbox_ = new QCheckBox(QStringLiteral("C2 error pointers for direct CD playback (Windows SPTD / Linux SG_IO)"));
    cd_playback_c2_checkbox_->setObjectName(QStringLiteral("cdPlaybackUseC2"));
    cd_playback_c2_checkbox_->setChecked(placeholder_toggles_[QStringLiteral("cd_use_c2_var")]->isChecked());
    connect(cd_playback_c2_checkbox_, &QCheckBox::toggled, this, [this](bool checked) {
        QSignalBlocker b(placeholder_toggles_[QStringLiteral("cd_use_c2_var")]);
        placeholder_toggles_[QStringLiteral("cd_use_c2_var")]->setChecked(checked);
        save_cd_c2_setting();
    });
    cd_pb_layout->addWidget(cd_playback_c2_checkbox_);

    cat_layouts[QStringLiteral("CD ripper")]->insertWidget(0, cd_auto_metadata_checkbox_);
    media_->set_cd_playback_options(
        placeholder_toggles_[QStringLiteral("cd_use_c2_var")]->isChecked(),
        placeholder_toggles_[QStringLiteral("cd_bitperfect_var")]->isChecked()
    );

    playback_output_ = new PlaybackOutputSettingsWidget(media_, settings_, placeholder_toggles_[QStringLiteral("exclusive_var")]);
    cat_layouts[QStringLiteral("Playback")]->addWidget(playback_output_);
    cat_layouts[QStringLiteral("Playback")]->addWidget(cd_pb_sec);
    connect(placeholder_toggles_[QStringLiteral("exclusive_var")], &QCheckBox::toggled, this, [this](bool) { sync_settings(); });
    connect(placeholder_toggles_[QStringLiteral("eq_on_var")], &QCheckBox::toggled, this, [this](bool) { apply_equalizer(); });

    /* Conversion Tab: Encoder Backend + Local Scored Benchmark */
    QVBoxLayout *conv_layout = cat_layouts[QStringLiteral("Conversion")];
    auto *enc_lbl = new QLabel(QStringLiteral("Encoder backend (single-track, batch conversion and .7ZLAF CD ripping):"));
    enc_lbl->setObjectName(QStringLiteral("encoderBackendLabel"));
    enc_lbl->setWordWrap(true);
    conv_layout->addWidget(enc_lbl);

    encoder_backend_combo_ = new QComboBox();
    encoder_backend_combo_->setObjectName(QStringLiteral("encoderBackend"));
    for (const auto &spec : encoder_backend_specs()) {
        encoder_backend_combo_->addItem(spec.label, spec.id);
    }
    bool inv_backend = false;
    QString backend_warn;
    const QString init_backend = normalize_encoder_backend_id(
        settings_->value(QStringLiteral("conversion/encoder_backend"), QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD)).toString(),
        &inv_backend,
        &backend_warn
    );
    encoder_backend_combo_->setCurrentIndex(std::max(0, encoder_backend_combo_->findData(init_backend)));
    conv_layout->addWidget(encoder_backend_combo_);

    encoder_backend_note_ = new QLabel();
    encoder_backend_note_->setObjectName(QStringLiteral("encoderBackendNote"));
    encoder_backend_note_->setWordWrap(true);
    conv_layout->addWidget(encoder_backend_note_);
    update_encoder_backend_note();
    sync_encoder_version_ui();
    connect(encoder_backend_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { save_encoder_backend_setting(); });

    encoder_benchmark_ = new EncoderBenchmarkPanel(
        media_,
        [this]() { return encoder_backend_combo_->currentData().toString(); },
        [this]() { return single_conversion_ ? single_conversion_->profile_combo()->currentText() : QStringLiteral("Fast"); }
    );
    conv_layout->addWidget(encoder_benchmark_);

    /* Diagnostics Tab */
    QVBoxLayout *diag_layout = cat_layouts[QStringLiteral("Diagnostics")];
    auto *diag_note = new QLabel(QStringLiteral(
        "Live session diagnostics log. Enable Verbose logging for subsystem telemetry. "
        "Auto-export / Export now write under applicationDirPath/ZLAF Logs (CD rip_log.txt stays with album folders)."
    ));
    diag_note->setWordWrap(true);
    diag_layout->addWidget(diag_note);
    auto *diag_btn_row = new QHBoxLayout();
    auto *clr_diag = new QPushButton(QStringLiteral("Clear diagnostics log"));
    clr_diag->setObjectName(QStringLiteral("clearDiagnosticsLog"));
    connect(clr_diag, &QPushButton::clicked, this, &PreviewWindow::clear_diagnostics_log);
    diag_btn_row->addWidget(clr_diag);
    export_diagnostics_button_ = new QPushButton(QStringLiteral("Export now"));
    export_diagnostics_button_->setObjectName(QStringLiteral("exportDiagnosticsNow"));
    export_diagnostics_button_->setToolTip(QStringLiteral("Write an atomic snapshot of this session log under ZLAF Logs."));
    connect(export_diagnostics_button_, &QPushButton::clicked, this, &PreviewWindow::export_diagnostics_now);
    diag_btn_row->addWidget(export_diagnostics_button_);
    diag_btn_row->addStretch();
    diag_layout->addLayout(diag_btn_row);

    diagnostics_terminal_ = new QTextBrowser();
    diagnostics_terminal_->setObjectName(QStringLiteral("diagnosticsTerminal"));
    diagnostics_terminal_->setMinimumHeight(140);
    if (diagnostics_terminal_->document()) {
        diagnostics_terminal_->document()->setMaximumBlockCount(5000);
    }
    diag_layout->addWidget(diagnostics_terminal_, 1);

    auto *enc_log_label = new QLabel(QStringLiteral("Encoder telemetry (25 Hz ring buffer)"));
    enc_log_label->setObjectName(QStringLiteral("encoderLogLabel"));
    diag_layout->addWidget(enc_log_label);
    encoder_log_view_ = new QPlainTextEdit();
    encoder_log_view_->setObjectName(QStringLiteral("encoderLogView"));
    encoder_log_view_->setReadOnly(true);
    encoder_log_view_->setMaximumBlockCount(5000);
    encoder_log_view_->setMinimumHeight(120);
    encoder_log_view_->setPlaceholderText(QStringLiteral("Structured encode progress events appear here during Single / Batch / CD encode jobs."));
    diag_layout->addWidget(encoder_log_view_, 1);
    if (media_->encoder_log_sink()) {
        media_->encoder_log_sink()->set_output(encoder_log_view_);
    }

    refresh_diagnostics_views();
    if (diagnostics_verbose_enabled()) {
        emit_diagnostics_environment_banner();
    }

    for (auto it = cat_layouts.begin(); it != cat_layouts.end(); ++it) {
        if (it.key() != QStringLiteral("Diagnostics")) {
            it.value()->addStretch();
        }
    }

    /* Tab 7: System info */
    create_system_info_tab();

    settings_status_ = new QLabel(settings_dialog_);
    settings_status_->setObjectName(QStringLiteral("settingsStatus"));
    settings_status_->setWordWrap(true);
    startup_settings_warning_ = inv_backend ? backend_warn : QString();
    if (!startup_settings_warning_.isEmpty()) {
        settings_status_->setText(startup_settings_warning_);
    }
    dialog_layout->addWidget(settings_status_);

    auto *footer = new QHBoxLayout();
    auto *about_btn = new QPushButton(QStringLiteral("About 7ZLAF Studio"), settings_dialog_);
    about_btn->setObjectName(QStringLiteral("openAbout"));
    connect(about_btn, &QPushButton::clicked, this, &PreviewWindow::open_about);
    footer->addWidget(about_btn);

    auto *reset_btn = new QPushButton(QStringLiteral("Reset all settings..."), settings_dialog_);
    reset_btn->setObjectName(QStringLiteral("resetAllSettings"));
    connect(reset_btn, &QPushButton::clicked, this, &PreviewWindow::reset_all_settings);
    footer->addWidget(reset_btn);

    auto *close_box = new QDialogButtonBox(QDialogButtonBox::Close, settings_dialog_);
    connect(close_box, &QDialogButtonBox::rejected, settings_dialog_, &QDialog::close);
    footer->addWidget(close_box);
    dialog_layout->addLayout(footer);

    connect(button, &QToolButton::clicked, this, &PreviewWindow::open_settings);
    connect(theme_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { save_glass_settings(); });
    connect(mica_checkbox_, &QCheckBox::toggled, this, [this](bool) { save_glass_settings(); });
    connect(glass_checkbox_, &QCheckBox::toggled, this, [this](bool) { save_glass_settings(); });
    connect(opacity_slider_, &QSlider::valueChanged, this, [this](int) { save_glass_settings(); });
    connect(shaft_checkbox_, &QCheckBox::toggled, this, [this](bool) { save_glass_settings(); });
    connect(shaft_slider_, &QSlider::valueChanged, this, [this](int) { save_glass_settings(); });
    connect(blur_slider_, &QSlider::valueChanged, this, [this](int) { save_glass_settings(); });
    connect(edge_slider_, &QSlider::valueChanged, this, [this](int) { save_glass_settings(); });

    return button;
}

void PreviewWindow::create_system_info_tab() {
    QVBoxLayout *layout = create_settings_tab(QStringLiteral("System info"));
    auto *note = new QLabel(QStringLiteral(
        "Detect system and GPU hardware locally using the bundled MIT-licensed lfreist/hwinfo library on Windows and Linux. "
        "No separate HWiNFO application, Pro licence, downloads or elevation required. Native OS diagnostics remain available if the helper fails or device access is restricted."
    ));
    note->setWordWrap(true);
    layout->addWidget(note);

    auto *renderer = new QLabel(QStringLiteral(
        "Rendering diagnostics: Qt Widgets / QPainter simulated glass. A detected GPU is hardware inventory, not proof the preview uses that GPU or has hardware-accelerated playback."
    ));
    renderer->setWordWrap(true);
    layout->addWidget(renderer);

    auto *row = new QHBoxLayout();
    system_info_refresh_ = new QPushButton(QStringLiteral("Detect / refresh system info"));
    system_info_refresh_->setObjectName(QStringLiteral("detectSystemInfo"));
    connect(system_info_refresh_, &QPushButton::clicked, this, &PreviewWindow::refresh_system_info);
    row->addWidget(system_info_refresh_);

    system_info_copy_ = new QPushButton(QStringLiteral("Copy report"));
    system_info_copy_->setObjectName(QStringLiteral("copySystemInfo"));
    system_info_copy_->setEnabled(false);
    connect(system_info_copy_, &QPushButton::clicked, this, [this]() {
        if (QClipboard *cb = QApplication::clipboard()) {
            cb->setText(system_info_report_->toPlainText());
        }
    });
    row->addWidget(system_info_copy_);
    layout->addLayout(row);

    system_info_status_ = new QLabel(QStringLiteral("Not queried. Select Detect to run a local hardware inventory."));
    system_info_status_->setWordWrap(true);
    layout->addWidget(system_info_status_);

    system_info_report_ = new QTextBrowser();
    system_info_report_->setObjectName(QStringLiteral("systemInfoReport"));
    system_info_report_->setOpenExternalLinks(false);
    system_info_report_->setOpenLinks(false);
    system_info_report_->setMinimumHeight(180);
    system_info_report_->setPlainText(runtime_info_->text());
    layout->addWidget(system_info_report_, 1);
}

void PreviewWindow::refresh_system_info() {
    /* Hardware inventory runs only when the user clicks Detect / refresh.
     * Startup CD poll is handled separately in showEvent. */
    if (system_info_worker_ != nullptr) return;
    system_info_refresh_->setEnabled(false);
    system_info_copy_->setEnabled(false);
    system_info_status_->setText(QStringLiteral("Detecting hardware in the background..."));

    auto holder = std::make_shared<QString>();
    QThread *th = QThread::create([holder]() {
        char buf[8192]{};
        if (zlaf_collect_system_info(buf, sizeof(buf)) == ZLAF_OK) {
            *holder = QString::fromUtf8(buf);
        }
    });
    system_info_worker_ = th;
    connect(th, &QThread::finished, this, [this, th, holder]() {
        if (system_info_worker_ == th) system_info_worker_ = nullptr;
        th->deleteLater();
        if (!holder->isEmpty()) {
            system_info_report_->setPlainText(runtime_info_->text() + QStringLiteral("\n\n") + *holder);
            system_info_copy_->setEnabled(true);
            system_info_status_->setText(QStringLiteral("Detection finished. Source and any provider failures are listed in the report."));
            update_encoder_backend_note();
        } else {
            system_info_status_->setText(QStringLiteral("Hardware detection ended without a report."));
        }
        system_info_refresh_->setEnabled(true);
    });
    th->start();
}

void PreviewWindow::update_encoder_backend_note() {
    const QString bid = encoder_backend_combo_->currentData().toString();
    const auto spec = get_encoder_backend_spec(bid);
    encoder_backend_combo_->setToolTip(spec.description);
    encoder_backend_note_->setText(spec.description + QStringLiteral("\n\n") + format_encoder_budget_notice(spec.id));
}

void PreviewWindow::sync_encoder_version_ui() {
    if (!encoder_backend_combo_) return;
    const QString bid = normalize_encoder_backend_id(encoder_backend_combo_->currentData().toString());
    const QString gen = encoder_generation_ui_label(bid);
    const QString container = encoder_container_ui_label(bid);
    settings_->setValue(QStringLiteral("encoder/format_version"), gen);
    if (encoder_backend_combo_) {
        encoder_backend_combo_->setAccessibleName(
            QStringLiteral("Encoder backend (%1, container %2)").arg(gen, container)
        );
    }
    update_encoder_backend_note();
    if (single_conversion_) single_conversion_->refresh_encoder_notice();
    if (batch_conversion_) batch_conversion_->refresh_encoder_notice();
    if (disc_page_) disc_page_->update_format_ui();
    if (metadata_editor_) metadata_editor_->refresh_encoder_version_labels(bid);
    if (encoder_benchmark_) encoder_benchmark_->refresh_encoder_version_labels(bid);
    if (auto *art_btn = findChild<QPushButton *>(QStringLiteral("openArtworkTags"))) {
        art_btn->setToolTip(QStringLiteral("Open the Metadata editor for the current or selected %1 file")
                                .arg(container));
    }
    append_verbose_diagnostic(
        QStringLiteral("encoder"),
        QStringLiteral("Encoder UI synced to %1 (%2 container, backend %3)")
            .arg(gen, container, bid)
    );
}

void PreviewWindow::save_encoder_backend_setting() {
    startup_settings_warning_.clear();
    const QString bid = normalize_encoder_backend_id(encoder_backend_combo_->currentData().toString());
    settings_->setValue(QStringLiteral("conversion/encoder_backend"), bid);
    sync_encoder_version_ui();
    sync_settings();
}

void PreviewWindow::save_cd_c2_setting() {
    const bool checked = placeholder_toggles_[QStringLiteral("cd_use_c2_var")]->isChecked();
    if (cd_playback_c2_checkbox_) {
        QSignalBlocker b(cd_playback_c2_checkbox_);
        cd_playback_c2_checkbox_->setChecked(checked);
    }
    settings_->setValue(QStringLiteral("cd/use_c2"), checked);
    media_->set_cd_playback_options(checked, media_->cd_dsp_bypass());
    sync_settings();
}

void PreviewWindow::save_cd_auto_metadata_setting() {
    settings_->setValue(QStringLiteral("cd/auto_online_metadata"), cd_auto_metadata_checkbox_->isChecked());
    sync_settings();
}

void PreviewWindow::save_placeholder_settings() {
    for (auto it = placeholder_toggles_.begin(); it != placeholder_toggles_.end(); ++it) {
        if (it.key() == QStringLiteral("eq_on_var") ||
            it.key() == QStringLiteral("cd_use_c2_var") ||
            it.key() == QStringLiteral("exclusive_var") ||
            it.key() == QStringLiteral("verbose_logging_var") ||
            it.key() == QStringLiteral("export_logs_var")) {
            continue;
        }
        settings_->setValue(QStringLiteral("placeholders/%1").arg(it.key()), it.value()->isChecked());
    }
    sync_settings();
}

void PreviewWindow::sync_settings() {
    settings_->sync();
    if (settings_->status() != QSettings::NoError) {
        settings_status_->setText(QStringLiteral("Settings could not be saved. Check your settings storage permissions."));
    } else if (!startup_settings_warning_.isEmpty()) {
        settings_status_->setText(startup_settings_warning_);
    } else {
        settings_status_->clear();
    }
}

void PreviewWindow::reset_all_settings() {
    const int res = show_message(
        settings_dialog_,
        QMessageBox::Question,
        QStringLiteral("Reset all settings?"),
        QStringLiteral("Restore all application settings to their defaults?\nInstaller folders and media files are not changed."),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No
    );
    if (res != QMessageBox::Yes) return;

    const QVariant kept_default_out_dir = settings_->value(QStringLiteral("setup/default_output_dir"));
    const bool has_setup_completed = settings_->contains(QStringLiteral("setup/initial_setup_completed"));
    const bool kept_setup_completed = settings_->value(QStringLiteral("setup/initial_setup_completed"), false).toBool();
    const bool kept_xdg_installed = settings_->value(QStringLiteral("setup/xdg_desktop_installed"), false).toBool();

    settings_->clear();
    if (kept_default_out_dir.isValid() && !kept_default_out_dir.toString().trimmed().isEmpty()) {
        settings_->setValue(QStringLiteral("setup/default_output_dir"), kept_default_out_dir.toString().trimmed());
    }
    if (has_setup_completed) {
        settings_->setValue(QStringLiteral("setup/initial_setup_completed"), kept_setup_completed);
    }
    if (kept_xdg_installed) {
        settings_->setValue(QStringLiteral("setup/xdg_desktop_installed"), true);
    }
    startup_settings_warning_.clear();
    theme_combo_->setCurrentIndex(0);
    mica_checkbox_->setChecked(true);
    glass_checkbox_->setChecked(false);
    opacity_slider_->setValue(94);
    shaft_checkbox_->setChecked(true);
    shaft_slider_->setValue(55);
    blur_slider_->setValue(8);
    edge_slider_->setValue(60);
    for (const auto &ts : kLegacyToggles) {
        if (auto *chk = placeholder_toggles_.value(QString::fromLatin1(ts.key))) {
            chk->setChecked(ts.default_val);
        }
    }
    cd_auto_metadata_checkbox_->setChecked(true);
    encoder_backend_combo_->setCurrentIndex(std::max(0, encoder_backend_combo_->findData(QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD))));
    if (playback_output_) playback_output_->reset();
    for (auto *sl : eq_sliders_) {
        QSignalBlocker b(sl);
        sl->setValue(0);
    }
    apply_equalizer();
    save_glass_settings();
}

void PreviewWindow::open_settings() {
    settings_dialog_->show();
    settings_dialog_->raise();
    settings_dialog_->activateWindow();
}

AppearanceDialog *PreviewWindow::create_about_dialog_instance() {
    auto *dialog = new AppearanceDialog(this, settings_dialog_);
    dialog->setObjectName(QStringLiteral("aboutDialog"));
    dialog->setWindowTitle(QStringLiteral("About 7ZLAF Studio"));
    dialog->resize(600, 680);

    auto *layout = new QVBoxLayout(dialog);
    auto *heading = new QHBoxLayout();
    auto *logo = new QLabel(dialog);
    logo->setPixmap(windowIcon().pixmap(64, 64));
    heading->addWidget(logo);

    auto *details = new QLabel(
        QStringLiteral("7ZLAF Studio\nNative C11/C++23 build (Qt interface)\nVersion: %1")
            .arg(QString::fromLatin1(kPreviewVersion)),
        dialog
    );
    details->setObjectName(QStringLiteral("aboutVersion"));
    details->setWordWrap(true);
    heading->addWidget(details, 1);
    layout->addLayout(heading);

    auto *notice = new QLabel(
        QStringLiteral("%1: Native C11/C++23 Qt 6 build over in-process lib7zlaf with responsive player and full-screen controls, parallel V6 encoding, direct .7ZLAF CD ripping and configurable CD loading without autoplay.")
            .arg(QString::fromLatin1(kPreviewVersion)),
        dialog
    );
    notice->setObjectName(QStringLiteral("aboutNotice"));
    notice->setWordWrap(true);
    layout->addWidget(notice);

    auto *rt = new QLabel(runtime_info_->text(), dialog);
    rt->setObjectName(QStringLiteral("aboutRuntime"));
    rt->setWordWrap(true);
    rt->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(rt);

    auto *hist_title = new QLabel(QStringLiteral("C++23 beta, release candidate and preview history"), dialog);
    hist_title->setObjectName(QStringLiteral("sectionTitle"));
    layout->addWidget(hist_title);

    auto *changes = new QLabel(QString::fromLatin1(kPreviewChanges), dialog);
    changes->setObjectName(QStringLiteral("aboutChanges"));
    changes->setWordWrap(true);
    auto *scroll = new QScrollArea(dialog);
    scroll->setObjectName(QStringLiteral("aboutScroll"));
    scroll->setMinimumHeight(110);
    scroll->setWidgetResizable(true);
    scroll->setWidget(changes);
    layout->addWidget(scroll, 1);

    auto *ai_title = new QLabel(QStringLiteral("AI Disclosure"), dialog);
    ai_title->setObjectName(QStringLiteral("sectionTitle"));
    layout->addWidget(ai_title);

    auto *ai_disc = new QLabel(QString::fromLatin1(kAboutAiDisclosure), dialog);
    ai_disc->setObjectName(QStringLiteral("aboutAiDisclosure"));
    ai_disc->setWordWrap(true);
    ai_disc->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(ai_disc);

    auto *lic_title = new QLabel(QStringLiteral("Licences"), dialog);
    lic_title->setObjectName(QStringLiteral("sectionTitle"));
    layout->addWidget(lic_title);

    auto *lic_label = new QLabel(
        QString::fromUtf8(zlaf_license_notice()) +
            QStringLiteral("\n\nIcons from SVG Repo (https://www.svgrepo.com): Orchid Line Interface Icons by Orchid (MIT License; see SVGRepo-Orchid-MIT.txt)."),
        dialog
    );
    lic_label->setObjectName(QStringLiteral("aboutLicenses"));
    lic_label->setWordWrap(true);
    lic_label->setTextFormat(Qt::PlainText);
    lic_label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto *lic_scroll = new QScrollArea(dialog);
    lic_scroll->setObjectName(QStringLiteral("aboutLicenseScroll"));
    lic_scroll->setMinimumHeight(170);
    lic_scroll->setWidgetResizable(true);
    lic_scroll->setWidget(lic_label);
    layout->addWidget(lic_scroll, 1);

    auto *lic_button = new QPushButton(QStringLiteral("View full licence texts..."), dialog);
    lic_button->setObjectName(QStringLiteral("viewLicenseTexts"));
    connect(lic_button, &QPushButton::clicked, this, [this, dialog]() {
        if (auto *lic = create_licenses_dialog_instance(dialog)) {
            lic->setAttribute(Qt::WA_DeleteOnClose);
            lic->show();
        }
    });
    layout->addWidget(lic_button, 0, Qt::AlignLeft);

    auto *link = new QLabel(changelog_link_html(is_dark_theme()), dialog);
    link->setObjectName(QStringLiteral("fullChangelogLink"));
    link->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    connect(link, &QLabel::linkActivated, this, [this, dialog](const QString &) {
        open_changelog(dialog);
    });
    layout->addWidget(link);

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Ok, dialog);
    connect(btns, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
    layout->addWidget(btns);
    return dialog;
}

void PreviewWindow::open_about() {
    auto *dialog = create_about_dialog_instance();
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
}

AppearanceDialog *PreviewWindow::create_changelog_dialog_instance(QWidget *parent_widget) {
    QFile html_file(QStringLiteral(":/assets/full-changelog.html"));
    if (!html_file.open(QIODevice::ReadOnly)) {
        return nullptr;
    }
    const QString page = QString::fromUtf8(html_file.readAll());

    auto *dialog = new AppearanceDialog(this, parent_widget ? parent_widget : this);
    dialog->setObjectName(QStringLiteral("changelogDialog"));
    dialog->setWindowTitle(QStringLiteral("7ZLAF Studio - Full change log"));
    dialog->resize(780, 600);

    auto *layout = new QVBoxLayout(dialog);
    auto *browser = new QTextBrowser(dialog);
    browser->setObjectName(QStringLiteral("fullChangelog"));
    browser->setAccessibleName(QStringLiteral("Full preview and master release history"));
    browser->setOpenExternalLinks(false);
    browser->setOpenLinks(false);
    browser->setHtml(page);
    layout->addWidget(browser);

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    connect(btns, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    layout->addWidget(btns);
    return dialog;
}

AppearanceDialog *PreviewWindow::create_licenses_dialog_instance(QWidget *parent_widget) {
    struct LicenseDoc { const char *label; const char *resource; };
    static const std::array<LicenseDoc, 10> kDocs = {{
        {"7ZLAF Studio - MIT License (LICENSE)", ":/licenses/LICENSE.txt"},
        {"Project caveats and third-party notices (NOTICE)", ":/licenses/NOTICE.txt"},
        {"Qt 6 LGPL notice and relinking", ":/licenses/Qt6-LGPL-NOTICE.txt"},
        {"GNU LGPL v3.0 (Qt 6)", ":/licenses/LGPL-3.0.txt"},
        {"GNU GPL v3.0 (referenced by LGPL v3.0)", ":/licenses/GPL-3.0.txt"},
        {"libbamboozmr (PandaCo) - MIT", ":/licenses/libbamboozmr-MIT.txt"},
        {"LZMA SDK 26.07 (libbamboozmr core) - Public Domain", ":/licenses/lzma-sdk-26.07-PUBLIC-DOMAIN.txt"},
        {"lfreist/hwinfo - MIT", ":/licenses/lfreist-hwinfo-MIT.txt"},
        {"PCI ID database - BSD-3-Clause", ":/licenses/PCI-IDS-LICENSE.txt"},
        {"Icons from SVG Repo (Orchid Line Interface Icons) - MIT", ":/licenses/SVGRepo-Orchid-MIT.txt"},
    }};

    auto *dialog = new AppearanceDialog(this, parent_widget ? parent_widget : this);
    dialog->setObjectName(QStringLiteral("licensesDialog"));
    dialog->setWindowTitle(QStringLiteral("7ZLAF Studio - Full licence texts"));
    dialog->resize(780, 620);

    auto *layout = new QVBoxLayout(dialog);
    auto *selector = new QComboBox(dialog);
    selector->setObjectName(QStringLiteral("licenseSelector"));
    auto *browser = new QTextBrowser(dialog);
    browser->setObjectName(QStringLiteral("licenseText"));
    browser->setAccessibleName(QStringLiteral("Full licence text"));
    browser->setOpenLinks(false);
    browser->setOpenExternalLinks(false);
    for (const auto &doc : kDocs) {
        selector->addItem(QString::fromUtf8(doc.label), QString::fromLatin1(doc.resource));
    }
    auto load = [browser, selector]() {
        QFile f(selector->currentData().toString());
        if (f.open(QIODevice::ReadOnly)) {
            browser->setPlainText(QString::fromUtf8(f.readAll()));
        } else {
            browser->setPlainText(QStringLiteral("Licence text is unavailable in this build."));
        }
    };
    connect(selector, QOverload<int>::of(&QComboBox::currentIndexChanged), dialog, [load](int) { load(); });
    load();
    layout->addWidget(selector);
    layout->addWidget(browser, 1);

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    connect(btns, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    layout->addWidget(btns);
    return dialog;
}

void PreviewWindow::open_changelog(QWidget *parent_widget) {
    auto *dialog = create_changelog_dialog_instance(parent_widget);
    if (!dialog) {
        show_message(parent_widget, QMessageBox::Warning, QStringLiteral("Change log unavailable"),
                     QStringLiteral("The bundled change log could not be opened."),
                     QMessageBox::Ok, QMessageBox::Ok);
        return;
    }
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
    append_diagnostic(QStringLiteral("changelog"), QStringLiteral("Opened bundled offline full change log."));
}

void PreviewWindow::update_theme() {
    const bool dark = is_dark_theme();
    const bool aero_win7 = !placeholder_toggles_.contains(QStringLiteral("aero_theme_var")) ||
                           placeholder_toggles_[QStringLiteral("aero_theme_var")]->isChecked();
    QString style = QString::fromLatin1(kStyleLight);
    if (dark) style += QString::fromLatin1(kStyleDark);
    if (!aero_win7) style += QString::fromLatin1(dark ? kStyleFlatDark : kStyleFlatLight);
    if (wayland_opacity_) style += QStringLiteral("\nQMainWindow#previewWindow { background: transparent; }");
    setStyleSheetIfChanged(this, style);

    for (auto *link : findChildren<QLabel *>(QStringLiteral("fullChangelogLink"))) {
        setLabelTextIfChanged(link, changelog_link_html(dark));
    }
    for (auto *bg : findChildren<GlassBackground *>()) {
        bg->set_dark(dark);
    }
    if (full_screen_glass_) full_screen_glass_->set_dark(dark);
    apply_native_appearance();
    for (const auto &dlg : appearance_dialogs_) {
        if (dlg) apply_dialog_appearance(dlg.data());
    }
}

void PreviewWindow::apply_native_appearance() {
    if (!mica_status_) return;
    if (!mica_supported_) {
        mica_status_->setText(QStringLiteral("Mica requires Windows 11 build 22621 or later with the Windows Qt platform."));
        return;
    }
    if (mica_checkbox_->isChecked()) {
        mica_status_->setText(QStringLiteral("Mica is requested for the window frame. Page backgrounds remain simulated; Windows may use a solid fallback."));
    } else {
        mica_status_->setText(QStringLiteral("Mica is off. Page backgrounds use simulated glass."));
    }
    if (isVisible()) {
        const QString err = apply_native_window_style(this, is_dark_theme(), mica_checkbox_->isChecked());
        if (!err.isEmpty()) mica_status_->setText(err);
    }
}

void PreviewWindow::apply_glass_settings() {
    const bool enabled = opacity_supported_ && glass_checkbox_->isChecked();
    const int op = opacity_slider_->value();
    opacity_slider_->setEnabled(enabled);
    opacity_label_->setText(QStringLiteral("Window opacity: %1%").arg(op));

    if (wayland_opacity_ && content_opacity_) {
        content_opacity_->setOpacity(enabled ? (op / 100.0) : 1.0);
        content_opacity_->setEnabled(enabled && op < 100);
        glass_status_->setText(QStringLiteral("Wayland transparency affects the app content and controls, not compositor-drawn window decorations. Desktop blur is not provided."));
    } else if (opacity_supported_) {
        setWindowOpacity(enabled ? (op / 100.0) : 1.0);
        glass_status_->setText(QStringLiteral("Applies to the entire window, including controls; may interfere with Mica. Desktop blur is not provided."));
    } else {
        glass_status_->setText(QStringLiteral("Window transparency is unavailable on Qt backend '%1'; the opaque glass style remains active.").arg(QApplication::platformName()));
    }

    for (const auto &dlg : appearance_dialogs_) {
        if (dlg) apply_dialog_appearance(dlg.data());
    }

    const bool fx_en = !placeholder_toggles_.contains(QStringLiteral("aero_fx_var")) ||
                       placeholder_toggles_[QStringLiteral("aero_fx_var")]->isChecked();
    const bool art_bg_en = !placeholder_toggles_.contains(QStringLiteral("aero_art_bg_var")) ||
                           placeholder_toggles_[QStringLiteral("aero_art_bg_var")]->isChecked();
    const int strength = shaft_slider_->value();

    shaft_checkbox_->setEnabled(fx_en);
    shaft_slider_->setEnabled(fx_en && shaft_checkbox_->isChecked());
    blur_slider_->setEnabled(fx_en);
    edge_slider_->setEnabled(fx_en);

    shaft_label_->setText(QStringLiteral("Light shaft intensity: %1%").arg(strength));
    blur_label_->setText(QStringLiteral("Simulated background blur: %1 px").arg(blur_slider_->value()));
    edge_label_->setText(QStringLiteral("Simulated edge refraction: %1%").arg(edge_slider_->value()));

    auto update_bg = [&](GlassBackground *bg) {
        if (!bg) return;
        bg->set_artwork_enabled(art_bg_en);
        bg->set_shaft_strength((fx_en && shaft_checkbox_->isChecked()) ? strength : 0);
        bg->set_glass_effects(fx_en ? blur_slider_->value() : 0, fx_en ? edge_slider_->value() : 0);
    };
    for (auto *bg : findChildren<GlassBackground *>()) update_bg(bg);
    update_bg(full_screen_glass_);
}

void PreviewWindow::save_glass_settings() {
    settings_->setValue(QStringLiteral("glass/enabled"), glass_checkbox_->isChecked());
    settings_->setValue(QStringLiteral("glass/opacity"), opacity_slider_->value());
    settings_->setValue(QStringLiteral("glass/shafts"), shaft_checkbox_->isChecked());
    settings_->setValue(QStringLiteral("glass/shaft_strength"), shaft_slider_->value());
    settings_->setValue(QStringLiteral("glass/blur"), blur_slider_->value());
    settings_->setValue(QStringLiteral("glass/edges"), edge_slider_->value());
    settings_->setValue(QStringLiteral("appearance/theme"), theme_combo_->currentData().toString());
    settings_->setValue(QStringLiteral("appearance/mica"), mica_checkbox_->isChecked());
    sync_settings();
    apply_glass_settings();
    update_theme();
}

void PreviewWindow::select_page_index(int index) {
    if (index < 0 || index >= pages_->count()) return;
    pages_->setCurrentIndex(index);
    if (navigation_->currentRow() != index) {
        QSignalBlocker b(navigation_);
        navigation_->setCurrentRow(index);
    }
    for (size_t i = 0; i < tab_buttons_.size(); ++i) {
        tab_buttons_[i]->setChecked(static_cast<int>(i) == index);
    }
    update_spectrum_processing_demand();
}

void PreviewWindow::showEvent(QShowEvent *event) {
    QMainWindow::showEvent(event);
    apply_native_appearance();
    if (!startup_cd_polled_) {
        startup_cd_polled_ = true;
        if (disc_page_ && disc_page_->monitor_timer() && disc_page_->monitor_timer()->isActive()) {
            disc_page_->poll_disc();
        }
    }
#ifdef _WIN32
    if (!win_media_ && QGuiApplication::platformName() == QStringLiteral("windows")) {
        win_media_ = new WindowsMediaIntegration(this, media_);
    }
#endif
}

void PreviewWindow::resizeEvent(QResizeEvent *event) {
    QMainWindow::resizeEvent(event);
    if (player_columns_) update_player_layout();
}

void PreviewWindow::update_player_layout() {
    if (width() < 1120) {
        player_columns_->setDirection(QBoxLayout::TopToBottom);
        player_main_->setMaximumWidth(QWIDGETSIZE_MAX);
        player_inspector_->setMaximumWidth(QWIDGETSIZE_MAX);
    } else {
        player_columns_->setDirection(QBoxLayout::LeftToRight);
        player_inspector_->setMaximumWidth(300);
    }
}

void PreviewWindow::closeEvent(QCloseEvent *event) {
    if (audio_device_monitor_ && !audio_device_monitor_->stop()) {
        report_media_status(QStringLiteral("Audio-device scan is stopping. Please close again when the scan finishes."));
        event->ignore();
        return;
    }
    if (media_ && !media_->shutdown()) {
        report_media_status(QStringLiteral("Stopping media workers. Please close again when the operation has finished."));
        event->ignore();
        return;
    }
    if (system_info_worker_ && system_info_worker_->isRunning()) {
        system_info_worker_->requestInterruption();
        if (!system_info_worker_->wait(2000)) {
            if (system_info_status_) {
                system_info_status_->setText(QStringLiteral("Hardware detection is stopping. Please close the window again shortly."));
            }
            event->ignore();
            return;
        }
    }
    flush_diagnostics_export();
#ifdef _WIN32
    if (win_media_) {
        win_media_->close();
    }
#endif
    if (mini_player_) mini_player_->close();
    if (full_screen_player_) full_screen_player_->close();
    QMainWindow::closeEvent(event);
}

void PreviewWindow::open_paths(const QStringList &raw_paths, bool autoplay) {
    QStringList valid;
    for (const QString &raw : raw_paths) {
        QString p = raw.trimmed();
        if (p.isEmpty()) continue;
        if (p.startsWith(QStringLiteral("file:"), Qt::CaseInsensitive)) {
            const QUrl url(p);
            if (url.isLocalFile()) p = url.toLocalFile();
        }
        if (!p.isEmpty()) valid << QFileInfo(p).absoluteFilePath();
    }
    if (valid.isEmpty()) return;

    const bool expand_siblings = valid.size() == 1 &&
                                 QFileInfo(valid.first()).isFile() &&
                                 audio_queue_.items.empty() &&
                                 placeholder_toggles_[QStringLiteral("autoload_sibling_folder_var")]->isChecked();
    const size_t before = audio_queue_.items.size();
    if (expand_siblings) {
        audio_queue_.add_files(valid);
        audio_queue_.add_folder(QFileInfo(valid.first()).absolutePath());
    } else {
        for (const QString &cand : valid) {
            if (QFileInfo(cand).isDir()) audio_queue_.add_folder(cand);
            else audio_queue_.add_files({cand});
        }
    }
    update_queue_view();
    if (autoplay && audio_queue_.items.size() > before) {
        QueueItem target;
        target.file_path = valid.first();
        const int idx = audio_queue_.index_of_identity(target.identity());
        media_->play_index(idx >= 0 ? idx : 0);
    }
}

void PreviewWindow::add_audio_files() {
    QStringList pats;
    for (const QString &ext : supported_audio_extensions()) pats << (QLatin1Char('*') + ext);
    const QStringList paths = QFileDialog::getOpenFileNames(
        this,
        QStringLiteral("Add audio files"),
        default_music_folder(),
        QStringLiteral("Audio files (%1);;All files (*)").arg(pats.join(QLatin1Char(' ')))
    );
    if (!paths.isEmpty()) open_paths(paths, false);
}

void PreviewWindow::add_audio_folder() {
    const QString folder = QFileDialog::getExistingDirectory(this, QStringLiteral("Add audio folder"), default_music_folder());
    if (!folder.isEmpty()) {
        audio_queue_.add_folder(folder);
        update_queue_view();
    }
}

void PreviewWindow::open_artwork_and_tags() {
    QString cand_path;
    if (media_->has_loaded_track() && !media_->current_item().is_cd_track) {
        cand_path = media_->current_item().file_path;
    } else if (queue_list_->currentRow() >= 0 && queue_list_->currentRow() < static_cast<int>(audio_queue_.items.size())) {
        const auto &it = audio_queue_.items[static_cast<size_t>(queue_list_->currentRow())];
        if (!it.is_cd_track) cand_path = it.file_path;
    }
    navigation_->setCurrentRow(5);
    if (!cand_path.isEmpty() && cand_path.endsWith(QStringLiteral(".7zlaf"), Qt::CaseInsensitive)) {
        metadata_editor_->load_source(cand_path);
    } else {
        report_media_status(QStringLiteral("Metadata editor opened. Select a %1 file to inspect or save a verified copy.")
                                .arg(encoder_container_ui_label(
                                    encoder_backend_combo_
                                        ? normalize_encoder_backend_id(encoder_backend_combo_->currentData().toString())
                                        : QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD))));
    }
}

void PreviewWindow::remove_queue_tracks() {
    if (!queue_table_->selectionModel()) return;
    std::vector<int> rows;
    for (const QModelIndex &idx : queue_table_->selectionModel()->selectedRows()) {
        rows.push_back(idx.row());
    }
    audio_queue_.remove_rows(std::move(rows));
    QSet<QString> live_identities;
    for (const auto &it : audio_queue_.items) {
        if (!it.is_cd_track) {
            live_identities.insert(it.identity());
        }
    }
    for (auto it = track_metadata_.begin(); it != track_metadata_.end();) {
        if (!live_identities.contains(it.key())) {
            it = track_metadata_.erase(it);
        } else {
            ++it;
        }
    }
    update_queue_view();
}

void PreviewWindow::clear_queue() {
    audio_queue_.clear();
    track_metadata_.clear();
    update_queue_view();
}

void PreviewWindow::update_queue_view() {
    const auto &items = audio_queue_.items;
    const int prev_sel = last_selected_queue_row_;
    {
        QSignalBlocker b1(queue_list_);
        QSignalBlocker b2(queue_table_);
        queue_list_->clear();
        queue_table_->setRowCount(static_cast<int>(items.size()));
        for (size_t row = 0; row < items.size(); ++row) {
            const QueueItem &it = items[row];
            if (!it.is_cd_track && !track_metadata_.contains(it.identity())) {
                track_metadata_.insert(it.identity(), inspect_audio_tags_and_art(it.file_path));
            }
            const TrackMetadataInfo meta = it.is_cd_track ? TrackMetadataInfo{} : track_metadata_.value(it.identity());

            queue_list_->addItem(it.display_name());
            queue_list_->item(static_cast<int>(row))->setToolTip(it.tooltip_text());

            const QString file_col = it.is_cd_track
                                         ? it.title
                                         : (meta.tags.value(QStringLiteral("title")).isEmpty() ? it.display_name() : meta.tags.value(QStringLiteral("title")));
            const QString artist_col = it.is_cd_track ? it.artist : meta.tags.value(QStringLiteral("artist"));
            const double dur = it.is_cd_track ? it.duration_sec : meta.duration_sec;
            const QString len_col = (dur > 0.0)
                                        ? QStringLiteral("%1:%2").arg(static_cast<int>(dur) / 60).arg(static_cast<int>(dur) % 60, 2, 10, QLatin1Char('0'))
                                        : QString();

            const QStringList cols = {QString::number(row + 1), file_col, artist_col, len_col};
            for (int c = 0; c < 4; ++c) {
                auto *cell = new QTableWidgetItem(cols[c]);
                cell->setToolTip(it.tooltip_text());
                queue_table_->setItem(static_cast<int>(row), c, cell);
            }
        }
        if (prev_sel >= 0 && prev_sel < static_cast<int>(items.size())) {
            last_selected_queue_row_ = prev_sel;
            queue_list_->setCurrentRow(prev_sel);
        } else {
            last_selected_queue_row_ = items.empty() ? -1 : 0;
            if (!items.empty()) queue_list_->setCurrentRow(0);
        }
    }
    queue_count_->setText(QStringLiteral("%1 queued tracks").arg(items.size()));
    if (clear_player_queue_button_) clear_player_queue_button_->setEnabled(!items.empty());
    media_->queue_changed();
    refresh_playback();
}

void PreviewWindow::apply_artwork_bytes(const QByteArray &art_data, bool warn_invalid) {
    QPixmap px;
    const bool ok = !art_data.isEmpty() && px.loadFromData(art_data);
    if (!art_data.isEmpty() && !ok && warn_invalid) {
        report_media_status(QStringLiteral("Album artwork could not be decoded; using the default artwork."));
    }
    if (px.isNull()) {
        px = QPixmap(QStringLiteral(":/assets/default-album-art.png"));
    }
    auto update_arts = [&](QWidget *scope) {
        if (!scope) return;
        for (auto *art : scope->findChildren<AlbumArt *>()) {
            art->artwork = px;
            art->setAccessibleName(ok ? QStringLiteral("Album artwork") : QStringLiteral("Default 7ZLAF logo album artwork"));
            art->update();
        }
    };
    update_arts(this);
    update_arts(mini_player_);
    update_arts(full_screen_player_);

    if (player_glass_) player_glass_->set_artwork(px);
    if (full_screen_glass_) full_screen_glass_->set_artwork(px);
}

void PreviewWindow::display_track(const QueueItem &item, const TrackMetadataInfo &meta) {
    if (!item.is_cd_track) {
        track_metadata_.insert(item.identity(), meta);
    }
    const QString title = meta.tags.value(QStringLiteral("title")).trimmed().isEmpty()
                              ? item.display_name()
                              : meta.tags.value(QStringLiteral("title")).trimmed();
    QStringList sub;
    if (!meta.tags.value(QStringLiteral("artist")).trimmed().isEmpty()) sub << meta.tags.value(QStringLiteral("artist")).trimmed();
    if (!meta.tags.value(QStringLiteral("album")).trimmed().isEmpty()) sub << meta.tags.value(QStringLiteral("album")).trimmed();
    const QString artist_album = sub.join(QStringLiteral(" - "));

    auto set_labels = [&](QWidget *scope) {
        if (!scope) return;
        for (auto *lbl : scope->findChildren<QLabel *>(QStringLiteral("currentTrack"))) {
            lbl->setText(title);
        }
        for (auto *lbl : scope->findChildren<QLabel *>(QStringLiteral("currentArtist"))) {
            lbl->setText(artist_album);
        }
    };
    set_labels(this);
    set_labels(mini_player_);
    set_labels(full_screen_player_);

    TrackMetadataInfo readout_meta = meta;
    finalize_track_derived_metrics(readout_meta);
    const bool is_7zlaf =
        !item.is_cd_track &&
        QFileInfo(item.file_path).suffix().compare(QStringLiteral("7zlaf"), Qt::CaseInsensitive) == 0;
    if (audio_format_) {
        QString codec_line;
        if (item.is_cd_track) {
            codec_line = join_middle_dots(
                {meta.mode_label.trimmed().isEmpty() ? QStringLiteral("Audio CD (16-bit)") : meta.mode_label.trimmed(),
                 QStringLiteral("44.1 kHz / 16-bit / Stereo")});
        } else {
            codec_line = format_track_codec_line(readout_meta, is_7zlaf);
        }
        audio_format_->setText(codec_line.isEmpty() ? QStringLiteral("Audio") : codec_line);
    }
    if (audio_metrics_) {
        if (item.is_cd_track) {
            audio_metrics_->clear();
        } else {
            audio_metrics_->setText(format_track_size_metrics(readout_meta));
        }
    }
    apply_artwork_bytes(meta.art_bytes, true);

    /* Update row in queue table with exact decoded tags & duration */
    const int row = audio_queue_.index_of_identity(item.identity());
    if (row >= 0 && row < queue_table_->rowCount()) {
        if (auto *c1 = queue_table_->item(row, 1)) c1->setText(title);
        if (auto *c2 = queue_table_->item(row, 2)) c2->setText(meta.tags.value(QStringLiteral("artist")));
        const int secs = static_cast<int>(meta.duration_sec);
        if (auto *c3 = queue_table_->item(row, 3)) {
            c3->setText(QStringLiteral("%1:%2").arg(secs / 60).arg(secs % 60, 2, 10, QLatin1Char('0')));
        }
    }
}

void PreviewWindow::refresh_playback() {
    if (output_status_) {
        output_status_->setText(media_->last_output_status());
    }
    if (!media_->has_loaded_track()) {
        if (audio_queue_.items.empty()) {
            auto reset_labels = [&](QWidget *scope) {
                if (!scope) return;
                for (auto *lbl : scope->findChildren<QLabel *>(QStringLiteral("currentTrack"))) {
                    lbl->setText(QStringLiteral("No track loaded"));
                }
                for (auto *lbl : scope->findChildren<QLabel *>(QStringLiteral("currentArtist"))) {
                    lbl->clear();
                }
            };
            reset_labels(this);
            reset_labels(mini_player_);
            reset_labels(full_screen_player_);
            if (audio_format_) audio_format_->setText(QStringLiteral("Select a queued track to play"));
            if (audio_metrics_) audio_metrics_->clear();
            apply_artwork_bytes({}, false);
        } else if (last_selected_queue_row_ >= 0 && last_selected_queue_row_ < static_cast<int>(audio_queue_.items.size())) {
            const QueueItem &sel = audio_queue_.items[static_cast<size_t>(last_selected_queue_row_)];
            if (sel.is_cd_track) {
                TrackMetadataInfo cdm;
                cdm.sample_rate = 44100;
                cdm.channels = 2;
                cdm.sample_width = 2;
                cdm.duration_sec = sel.duration_sec;
                cdm.mode_label = QStringLiteral("Audio CD (16-bit)");
                cdm.tags[QStringLiteral("title")] = sel.title;
                cdm.tags[QStringLiteral("artist")] = sel.artist;
                cdm.tags[QStringLiteral("album")] = sel.album;
                cdm.art_bytes = sel.art_bytes;
                display_track(sel, cdm);
            } else if (track_metadata_.contains(sel.identity())) {
                display_track(sel, track_metadata_.value(sel.identity()));
            }
        }
    }

    const bool has_q = !audio_queue_.items.empty();
    const bool active = media_->is_playing();
    const double pos = media_->position_seconds();
    const double dur = media_->duration_seconds();
    const int pos_i = static_cast<int>(pos);
    const int dur_i = static_cast<int>(dur);
    const QString time_txt = QStringLiteral("%1:%2 / %3:%4")
                                 .arg(pos_i / 60).arg(pos_i % 60, 2, 10, QLatin1Char('0'))
                                 .arg(dur_i / 60).arg(dur_i % 60, 2, 10, QLatin1Char('0'));

    for (auto &tc : transports_) {
        seeking_guard_ = true;
        {
            QSignalBlocker b(tc.progress);
            tc.progress->setRange(0, std::max(1, dur_i));
            tc.progress->setValue(std::clamp(pos_i, 0, std::max(1, dur_i)));
            setEnabledIfChanged(tc.progress, media_->has_loaded_track() && dur_i > 0);
        }
        seeking_guard_ = false;

        tc.time->setText(time_txt);
        tc.play->setText(active ? QStringLiteral("\u2161") : QStringLiteral("\u25B6"));
        setEnabledIfChanged(tc.play, has_q || media_->has_loaded_track());
        setEnabledIfChanged(tc.stop, active || media_->is_paused());
        setEnabledIfChanged(tc.previous, has_q);
        setEnabledIfChanged(tc.next, has_q);

        {
            QSignalBlocker b(tc.shuffle);
            tc.shuffle->setChecked(media_->shuffle_enabled());
            const QString sfull = media_->shuffle_enabled() ? QStringLiteral("Shuffle: On") : QStringLiteral("Shuffle: Off");
            tc.shuffle->setText(tc.compact ? QStringLiteral("\u21C4") : sfull);
            tc.shuffle->setToolTip(sfull);
        }
        {
            QSignalBlocker b(tc.loop);
            const QString mode = media_->loop_mode();
            tc.loop->setChecked(mode != QStringLiteral("off"));
            const QString lfull = (mode == QStringLiteral("all")) ? QStringLiteral("Loop: All")
                                : (mode == QStringLiteral("one")) ? QStringLiteral("Loop: One")
                                                                  : QStringLiteral("Loop: Off");
            const QString lcomp = (mode == QStringLiteral("all")) ? QStringLiteral("\u21BB All")
                                : (mode == QStringLiteral("one")) ? QStringLiteral("\u21BB 1")
                                                                  : QStringLiteral("\u21BB Off");
            tc.loop->setText(tc.compact ? lcomp : lfull);
            tc.loop->setToolTip(lfull + QStringLiteral(" (click to cycle Off / All / One)"));
        }
        if (tc.volume) {
            QSignalBlocker b(tc.volume);
            tc.volume->setValue(static_cast<int>(std::lround(media_->volume() * 100.0)));
            const bool cd_bp = media_->has_loaded_track() && media_->current_item().is_cd_track && media_->cd_dsp_bypass();
            const bool bypassed = media_->exclusive_enabled() || cd_bp;
            setEnabledIfChanged(tc.volume, !bypassed);
            tc.volume->setToolTip(media_->exclusive_enabled()
                                      ? QStringLiteral("Bypassed for bit-perfect output")
                                      : (cd_bp ? QStringLiteral("Bypassed for direct CD DSP-bypass mode")
                                               : QStringLiteral("Software volume")));
        }
    }
    if (clear_player_queue_button_) {
        setEnabledIfChanged(clear_player_queue_button_, has_q);
    }
    update_spectrum_processing_demand();
}

void PreviewWindow::refresh_player_cd_panel() {
    if (!player_cd_status_ || !disc_page_) return;
    const bool busy = media_->has_job(QStringLiteral("Task"));
    QComboBox *src_combo = disc_page_->drives_combo();
    QStringList drives;
    for (int i = 0; i < src_combo->count(); ++i) drives << src_combo->itemText(i);
    const QString cur_drive = src_combo->currentText();

    syncComboItemsIfChanged(player_cd_drives_, drives);
    if (!cur_drive.isEmpty()) {
        const int idx = player_cd_drives_->findText(cur_drive);
        if (idx >= 0 && player_cd_drives_->currentIndex() != idx) {
            QSignalBlocker b(player_cd_drives_);
            player_cd_drives_->setCurrentIndex(idx);
        }
    }
    setEnabledIfChanged(player_cd_drives_, !busy && !drives.isEmpty());
    for (auto *btn : player_cd_buttons_) {
        if (btn->objectName() == QStringLiteral("refreshPlayerCdDrives")) {
            setEnabledIfChanged(btn, !busy);
        } else {
            setEnabledIfChanged(btn, !busy && !cur_drive.isEmpty());
        }
    }

    const QByteArray &art = disc_page_->disc_artwork();
    if (!cd_panel_art_initialized_ || art != last_cd_panel_art_) {
        cd_panel_art_initialized_ = true;
        last_cd_panel_art_ = art;
        QPixmap px;
        if (art.isEmpty() || !px.loadFromData(art)) {
            px = QPixmap(QStringLiteral(":/assets/default-album-art.png"));
        }
        if (!px.isNull()) {
            player_cd_art_->setPixmap(px.scaled(56, 56, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        }
    }

    auto format_drive_prefix = [](const QString &d) {
        return d.endsWith(QLatin1Char(':')) ? d : (d + QLatin1Char(':'));
    };
    const auto &toc = disc_page_->current_toc();
    if (toc && !toc->tracks.empty()) {
        const auto &meta = disc_page_->disc_meta_result();
        QStringList parts;
        if (meta) {
            if (!meta->artist.isEmpty()) parts << meta->artist;
            if (!meta->album.isEmpty()) parts << meta->album;
            if (!meta->year.isEmpty()) parts << meta->year;
        }
        const QString dlbl = format_drive_prefix(toc->device.isEmpty() ? cur_drive : toc->device);
        if (!parts.isEmpty()) {
            player_cd_status_->setText(QStringLiteral("%1 %2 (%3 audio tracks)")
                                           .arg(dlbl, parts.join(QStringLiteral(" - ")))
                                           .arg(toc->tracks.size()));
        } else {
            player_cd_status_->setText(QStringLiteral("%1 Audio CD ready (%2 audio tracks)")
                                           .arg(dlbl)
                                           .arg(toc->tracks.size()));
        }
    } else if (!cur_drive.isEmpty()) {
        player_cd_status_->setText(QStringLiteral("%1 No audio CD loaded.").arg(format_drive_prefix(cur_drive)));
    } else {
        player_cd_status_->setText(QStringLiteral("No optical drive selected. Click Refresh drives to scan."));
    }
}

void PreviewWindow::apply_equalizer() {
    if (eq_sliders_.size() != 10 || !placeholder_toggles_.contains(QStringLiteral("eq_on_var"))) return;
    const bool enabled = placeholder_toggles_[QStringLiteral("eq_on_var")]->isChecked();
    std::array<int, 10> gains{};
    settings_->setValue(QStringLiteral("audio/eq_enabled"), enabled);
    for (size_t i = 0; i < 10; ++i) {
        gains[i] = eq_sliders_[i]->value();
        settings_->setValue(QStringLiteral("audio/eq_band_%1").arg(i), gains[i]);
    }
    sync_settings();
    media_->set_equalizer(enabled, gains);
}

QString PreviewWindow::infer_diagnostic_category(const QString &message) const {
    const QString low = message.toLower();
    const int row = navigation_ ? navigation_->currentRow() : 0;
    if (row == 2 || low.contains(QStringLiteral("optical")) || low.contains(QStringLiteral("cd ")) ||
        low.contains(QStringLiteral("audio cd")) || low.contains(QStringLiteral("ejected")) || low.contains(QStringLiteral("ripp"))) {
        return QStringLiteral("cd");
    }
    if (row == 4 || low.contains(QStringLiteral("batch"))) return QStringLiteral("batch");
    if (row == 3 || row == 5 || low.contains(QStringLiteral("converted")) || low.contains(QStringLiteral("encoded")) ||
        low.contains(QStringLiteral("metadata")) || low.contains(QStringLiteral(".7zlaf"))) {
        return QStringLiteral("encoder");
    }
    return QStringLiteral("player");
}

bool PreviewWindow::diagnostics_verbose_enabled() const {
    if (auto *chk = placeholder_toggles_.value(QStringLiteral("verbose_logging_var"))) {
        return chk->isChecked();
    }
    return settings_ && settings_->value(QStringLiteral("diagnostics/verbose_logging"), false).toBool();
}

bool PreviewWindow::diagnostics_export_enabled() const {
    if (auto *chk = placeholder_toggles_.value(QStringLiteral("export_logs_var"))) {
        return chk->isChecked();
    }
    return settings_ && settings_->value(QStringLiteral("diagnostics/export_logs"), false).toBool();
}

QString PreviewWindow::resolve_zlaf_logs_dir(bool *used_fallback) const {
    if (used_fallback) *used_fallback = false;
    const QString preferred = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("ZLAF Logs"));
    QDir pref_dir(preferred);
    if (pref_dir.exists() || QDir().mkpath(preferred)) {
        QTemporaryFile probe(preferred + QStringLiteral("/.zlaf_write_probe_XXXXXX"));
        probe.setAutoRemove(true);
        if (probe.open()) {
            probe.write("ok");
            probe.flush();
            return preferred;
        }
    }
    if (used_fallback) *used_fallback = true;
    const QString fallback = QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
                                 .filePath(QStringLiteral("ZLAF Logs"));
    QDir().mkpath(fallback);
    return fallback;
}

void PreviewWindow::emit_diagnostics_environment_banner() {
    if (diagnostics_banner_emitted_ && diagnostics_verbose_enabled()) {
        /* Allow re-emit when toggling verbose on; reset gate per toggle handler. */
    }
    diagnostics_banner_emitted_ = true;
    QString encoder = QStringLiteral("V6");
    if (encoder_backend_combo_) {
        const QString id = encoder_backend_combo_->currentData().toString();
        encoder = id.startsWith(QStringLiteral("v6"), Qt::CaseInsensitive) || id.contains(QStringLiteral("v6"))
                      ? QStringLiteral("V6")
                      : QStringLiteral("V5");
        if (id.contains(QStringLiteral("classic"), Qt::CaseInsensitive) ||
            id == QString::fromLatin1(ZLAF_BACKEND_CLASSIC)) {
            encoder = QStringLiteral("V5");
        }
    }
    const char *lzma = zlaf_lzma_version_string();
    const QString banner = QStringLiteral(
        "Environment | Studio %1 | OS %2 | Qt %3 (build %4) | libbamboozmr %5 | encoder %6 | platform %7")
        .arg(QString::fromLatin1(kPreviewVersion),
             QSysInfo::prettyProductName(),
             QString::fromLatin1(qVersion()),
             QString::fromLatin1(QT_VERSION_STR),
             QString::fromUtf8(lzma && lzma[0] ? lzma : "?"),
             encoder,
             QApplication::platformName());
    append_diagnostic(QStringLiteral("player"), banner, QStringLiteral("INFO"), false);
}

void PreviewWindow::append_verbose_diagnostic(const QString &category, const QString &message, const QString &level) {
    append_diagnostic(category, message, level, true);
}

bool PreviewWindow::append_diagnostic_line_to_export(const QString &line) {
    if (!diagnostics_export_enabled()) return false;
    if (diagnostics_export_dir_.isEmpty()) {
        bool fallback = false;
        diagnostics_export_dir_ = resolve_zlaf_logs_dir(&fallback);
        Q_UNUSED(fallback);
    }
    if (diagnostics_session_stamp_.isEmpty()) {
        diagnostics_session_stamp_ = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd"));
        const QString path = QDir(diagnostics_export_dir_)
                                 .filePath(QStringLiteral("zlaf_studio_%1.log").arg(diagnostics_session_stamp_));
        QFile hdr(path);
        if (hdr.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
            const QByteArray sess = QStringLiteral("=== Session %1 ===\n")
                                        .arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs))
                                        .toUtf8();
            hdr.write(sess);
        }
    }
    const QString path = QDir(diagnostics_export_dir_)
                             .filePath(QStringLiteral("zlaf_studio_%1.log").arg(diagnostics_session_stamp_));
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        return false;
    }
    out.write(line.toUtf8());
    out.write("\n", 1);
    return true;
}

void PreviewWindow::flush_diagnostics_export() {
    if (!diagnostics_export_enabled()) return;
    append_diagnostic_line_to_export(
        QStringLiteral("%1 [INFO] [player] Session end / flush")
            .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")))
    );
}

void PreviewWindow::export_diagnostics_now() {
    bool fallback = false;
    QString dir = resolve_zlaf_logs_dir(&fallback);
    if (fallback) {
        const QString chosen = QFileDialog::getExistingDirectory(
            this,
            QStringLiteral("Choose ZLAF Logs folder"),
            dir,
            QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks
        );
        if (!chosen.isEmpty()) {
            dir = chosen;
            fallback = false;
        }
    }
    QDir().mkpath(dir);
    const QString fname = QStringLiteral("zlaf_export_%1.log")
                              .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")));
    const QString path = QDir(dir).filePath(fname);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        append_diagnostic(QStringLiteral("player"),
                          QStringLiteral("Export failed: cannot write %1").arg(path),
                          QStringLiteral("ERROR"));
        return;
    }
    static const QMap<QString, QString> kCatLabels = {
        {QStringLiteral("player"), QStringLiteral("Player")},
        {QStringLiteral("cd"), QStringLiteral("CD")},
        {QStringLiteral("batch"), QStringLiteral("Batch")},
        {QStringLiteral("encoder"), QStringLiteral("Encoder")},
        {QStringLiteral("changelog"), QStringLiteral("Changelog")}
    };
    QByteArray blob;
    blob += QStringLiteral("=== 7ZLAF Studio diagnostics export %1 ===\n")
                .arg(QDateTime::currentDateTime().toString(Qt::ISODateWithMs))
                .toUtf8();
    for (const auto &e : diagnostic_entries_) {
        blob += QStringLiteral("%1 [%2] [%3] %4\n")
                    .arg(e.stamp, e.level, kCatLabels.value(e.category, e.category), e.message)
                    .toUtf8();
    }
    file.write(blob);
    if (!file.commit()) {
        append_diagnostic(QStringLiteral("player"),
                          QStringLiteral("Export failed committing %1").arg(path),
                          QStringLiteral("ERROR"));
        return;
    }
    append_diagnostic(QStringLiteral("player"),
                      QStringLiteral("Exported diagnostics to %1").arg(QDir::toNativeSeparators(path)));
}

void PreviewWindow::append_diagnostic(const QString &category, const QString &message, const QString &level, bool verbose_only) {
    static const QMap<QString, QString> kCatLabels = {
        {QStringLiteral("player"), QStringLiteral("Player")},
        {QStringLiteral("cd"), QStringLiteral("CD")},
        {QStringLiteral("batch"), QStringLiteral("Batch")},
        {QStringLiteral("encoder"), QStringLiteral("Encoder")},
        {QStringLiteral("changelog"), QStringLiteral("Changelog")}
    };
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
    constexpr qsizetype kMaxEntries = 5000;
    if (diagnostic_entries_.size() >= kMaxEntries) {
        diagnostic_entries_.pop_front();
    }
    diagnostic_entries_.push_back(DiagnosticEntry{stamp, category, message, level, verbose_only});
    const QString line = QStringLiteral("%1 [%2] [%3] %4").arg(stamp, level, category, message);
    if (diagnostics_export_enabled()) {
        append_diagnostic_line_to_export(line);
    }
    const QString formatted = QStringLiteral("%1 [%2] [%3] %4")
                                  .arg(stamp, level, kCatLabels.value(category, category), message);
    append_diagnostic_line_to_terminal(formatted, verbose_only);

    if (shared_diagnostics_bar_) {
        const bool verbose = diagnostics_verbose_enabled();
        if (!(verbose_only && !verbose)) {
            const QString tkey = QStringLiteral("terminal_%1_all").arg(category);
            if (auto *chk = placeholder_toggles_.value(tkey); chk && chk->isChecked()) {
                shared_diagnostics_bar_->setText(
                    QStringLiteral("[%1] [%2] %3").arg(stamp, kCatLabels.value(category, category), message)
                );
                shared_diagnostics_bar_->setVisible(true);
            }
        }
    }
}

void PreviewWindow::append_diagnostic_line_to_terminal(const QString &formatted_line, bool verbose_only) {
    if (!diagnostics_terminal_) return;
    if (verbose_only && !diagnostics_verbose_enabled()) return;
    QTextCursor cur = diagnostics_terminal_->textCursor();
    const bool was_empty = diagnostics_terminal_->document() && diagnostics_terminal_->document()->isEmpty();
    if (was_empty || diagnostics_terminal_->toPlainText() == QStringLiteral("No diagnostic events recorded yet.")) {
        diagnostics_terminal_->setPlainText(formatted_line);
        return;
    }
    cur.movePosition(QTextCursor::End);
    diagnostics_terminal_->setTextCursor(cur);
    diagnostics_terminal_->insertPlainText(QLatin1Char('\n') + formatted_line);
}

void PreviewWindow::clear_diagnostics_log() {
    diagnostic_entries_.clear();
    diagnostics_banner_emitted_ = false;
    if (media_ && media_->encoder_log_sink()) {
        media_->encoder_log_sink()->clear();
    }
    refresh_diagnostics_views();
}

void PreviewWindow::refresh_diagnostics_views() {
    static const QMap<QString, QString> kCatLabels = {
        {QStringLiteral("player"), QStringLiteral("Player")},
        {QStringLiteral("cd"), QStringLiteral("CD")},
        {QStringLiteral("batch"), QStringLiteral("Batch")},
        {QStringLiteral("encoder"), QStringLiteral("Encoder")},
        {QStringLiteral("changelog"), QStringLiteral("Changelog")}
    };
    const bool verbose = diagnostics_verbose_enabled();
    if (diagnostics_terminal_) {
        QStringList lines;
        for (const auto &e : diagnostic_entries_) {
            if (e.verbose_only && !verbose) continue;
            lines << QStringLiteral("%1 [%2] [%3] %4")
                         .arg(e.stamp, e.level, kCatLabels.value(e.category, e.category), e.message);
        }
        diagnostics_terminal_->setPlainText(lines.isEmpty() ? QStringLiteral("No diagnostic events recorded yet.") : lines.join(QLatin1Char('\n')));
    }
    if (shared_diagnostics_bar_) {
        QString latest_pinned;
        for (auto it = diagnostic_entries_.rbegin(); it != diagnostic_entries_.rend(); ++it) {
            if (it->verbose_only && !verbose) continue;
            const QString tkey = QStringLiteral("terminal_%1_all").arg(it->category);
            if (auto *chk = placeholder_toggles_.value(tkey); chk && chk->isChecked()) {
                latest_pinned = QStringLiteral("[%1] [%2] %3").arg(it->stamp, kCatLabels.value(it->category, it->category), it->message);
                break;
            }
        }
        if (!latest_pinned.isEmpty()) {
            shared_diagnostics_bar_->setText(latest_pinned);
            shared_diagnostics_bar_->setVisible(true);
        } else {
            shared_diagnostics_bar_->clear();
            shared_diagnostics_bar_->setVisible(false);
        }
    }
}

void PreviewWindow::report_media_status(const QString &message) {
    if (activity_) activity_->setText(message);
    statusBar()->showMessage(message);
    append_diagnostic(infer_diagnostic_category(message), message);
}

void PreviewWindow::report_media_error(const QString &message) {
    report_media_status(message);
    if (!suppress_modals_) {
        show_message(this, QMessageBox::Warning, QStringLiteral("Media operation failed"), message, QMessageBox::Ok, QMessageBox::Ok);
    }
}

int PreviewWindow::show_message(
    QWidget *parent_w,
    QMessageBox::Icon icon,
    const QString &title,
    const QString &text,
    QMessageBox::StandardButtons buttons,
    QMessageBox::StandardButton default_btn
) {
    AppearanceMessageBox box(this, parent_w ? parent_w : this);
    box.setIcon(icon);
    box.setWindowTitle(title);
    box.setTextFormat(Qt::PlainText);
    box.setText(text);
    box.setStandardButtons(buttons);
    box.setDefaultButton(default_btn);
    return box.exec();
}

void PreviewWindow::on_audio_inventory_changed(const std::vector<AudioEndpointChoice> &devices) {
    if (playback_output_ && !media_->is_closing()) {
        playback_output_->set_device_inventory(devices);
    }
}

void PreviewWindow::on_audio_device_added(const AudioEndpointChoice &device) {
    if (!playback_output_ || media_->is_closing() || suppress_modals_ || device.key.isEmpty()) return;
    const bool excl_active = placeholder_toggles_[QStringLiteral("exclusive_var")]->isChecked();
    const QString mode_hint = (excl_active && device.supports_exclusive)
                                  ? QStringLiteral("bit-perfect exclusive output")
                                  : (excl_active ? QStringLiteral("currently in exclusive mode") : QStringLiteral("shared output"));
    const int ans = show_message(
        this,
        QMessageBox::Question,
        QStringLiteral("New audio output detected"),
        QStringLiteral("New audio output detected:\n%1\n\nSwitch playback output to this device (%2)?").arg(device.name, mode_hint),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No
    );
    if (ans != QMessageBox::Yes) return;
    if (excl_active && !device.supports_exclusive) {
        const QString msg = QStringLiteral(
            "'%1' does not support bit-perfect exclusive mode. Kept current audio output and exclusive mode unchanged; "
            "disable Exclusive mode in Settings > Playback first to use shared output."
        ).arg(device.name);
        report_media_status(msg);
        show_message(this, QMessageBox::Warning, QStringLiteral("Incompatible exclusive output"), msg, QMessageBox::Ok, QMessageBox::Ok);
        return;
    }
    playback_output_->select_device_key(device.key);
    report_media_status(QStringLiteral("Switched audio output to %1.").arg(device.name));
}

} // namespace zlaf::qt
