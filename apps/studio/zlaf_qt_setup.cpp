#include "zlaf_qt_setup.hpp"
#include "zlaf_qt_styles.hpp"
#include "zlaf_qt_ui_guard.hpp"
#include "zlaf_qt_widgets.hpp"

#include <QApplication>
#include <QPalette>
#include <QtGlobal>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QPixmap>
#include <QScrollArea>
#include <QStandardPaths>
#include <QStyleHints>
#include <QVBoxLayout>

#include <algorithm>

namespace zlaf::qt {

namespace {

std::pair<QFrame *, QVBoxLayout *> make_setup_card(const QString &section_title) {
    auto *card = new QFrame();
    card->setObjectName(QStringLiteral("panel"));
    auto *vbox = new QVBoxLayout(card);
    vbox->setContentsMargins(14, 12, 14, 12);
    vbox->setSpacing(8);
    auto *hdr = new QLabel(section_title);
    hdr->setObjectName(QStringLiteral("sectionTitle"));
    vbox->addWidget(hdr);
    return {card, vbox};
}

QString resolve_linux_xdg_data_home(const QString &override_dir) {
    if (!override_dir.trimmed().isEmpty()) {
        return QDir::cleanPath(override_dir.trimmed());
    }
    const QString env_xdg = qEnvironmentVariable("XDG_DATA_HOME").trimmed();
    if (!env_xdg.isEmpty() && QDir::isAbsolutePath(env_xdg)) {
        return QDir::cleanPath(env_xdg);
    }
    const QString std_data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (!std_data.isEmpty()) {
        return QDir::cleanPath(std_data);
    }
    return QDir(QDir::homePath()).filePath(QStringLiteral(".local/share"));
}

} // namespace

bool should_show_linux_initial_setup(QSettings &settings, bool force_show) {
    if (force_show) {
        return true;
    }
#if defined(__linux__) && !defined(__ANDROID__)
    if (settings.value(QStringLiteral("setup/initial_setup_completed"), false).toBool()) {
        return false;
    }
    if (!settings.allKeys().isEmpty()) {
        /* Existing user upgrading from a prior release — preserve saved preferences untouched */
        settings.setValue(QStringLiteral("setup/initial_setup_completed"), true);
        settings.sync();
        return false;
    }
    return true;
#else
    (void)settings;
    return false;
#endif
}

LinuxFirstRunSetupDialog::LinuxFirstRunSetupDialog(
    QSettings *settings,
    const QString &override_xdg_data_home,
    QWidget *parent
) : QDialog(parent),
    settings_(settings),
    override_xdg_data_home_(override_xdg_data_home) {

    setObjectName(QStringLiteral("appearanceDialog"));
    setWindowTitle(QStringLiteral("7ZLAF Studio %1 - Initial Linux Setup").arg(QString::fromLatin1(kPreviewVersion)));
    setMinimumSize(640, 560);
    resize(740, 720);

    // Canonical original mark: multi-size ICO (taskbar/EXE) + full PNG (HiDPI chrome).
    QIcon win_icon(QStringLiteral(":/assets/7zlaf-studio.ico"));
    win_icon.addFile(QStringLiteral(":/assets/7zlaf-studio-icon.png"));
    if (win_icon.isNull()) {
        win_icon = QIcon(QStringLiteral(":/assets/7zlaf-studio-icon.png"));
    }
    setWindowIcon(win_icon);

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    /* Top Aero Header Banner */
    auto *header = new QFrame();
    header->setObjectName(QStringLiteral("header"));
    auto *header_row = new QHBoxLayout(header);
    header_row->setContentsMargins(14, 10, 14, 10);
    header_row->addWidget(new HeaderLogo(win_icon));
    auto *brand = new QLabel(QStringLiteral("7ZLAF Studio"));
    brand->setObjectName(QStringLiteral("brand"));
    header_row->addWidget(brand);
    header_row->addSpacing(8);
    auto *subtitle = new QLabel(
        QStringLiteral("%1 — First-Run Linux Setup (Wayland backend: %2)")
            .arg(QString::fromLatin1(kPreviewVersion), QApplication::platformName())
    );
    subtitle->setObjectName(QStringLiteral("notice"));
    subtitle->setWordWrap(true);
    header_row->addWidget(subtitle, 1);
    outer->addWidget(header);

    /* Scrollable Cards Area */
    auto *scroll = new QScrollArea();
    scroll->setObjectName(QStringLiteral("settingsScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);

    auto *content = new QWidget();
    content->setObjectName(QStringLiteral("settingsContent"));
    auto *cards = new QVBoxLayout(content);
    cards->setContentsMargins(16, 16, 16, 16);
    cards->setSpacing(12);

    auto *intro = new QLabel(QStringLiteral(
        "Welcome to 7ZLAF Studio. Configure your default folders, Wayland appearance, audio output routing, "
        "V6 lossless encoder budget, and desktop integration below. This setup window appears only once on a fresh install, "
        "and every option can be changed later in Settings."
    ));
    intro->setWordWrap(true);
    cards->addWidget(intro);

    /* Card 1: Default Rip & Conversion Output Folder */
    {
        auto [card, vbox] = make_setup_card(QStringLiteral("1. Default Rip && Conversion Output Folder"));
        auto *desc = new QLabel(QStringLiteral(
            "Choose where CD rips, single-track and batch .7ZLAF conversions, and edited metadata copies save by default. "
            "No existing folders or audio files are modified or deleted; input file browsing remains in your XDG Music folder."
        ));
        desc->setWordWrap(true);
        vbox->addWidget(desc);

        auto *path_row = new QHBoxLayout();
        output_dir_edit_ = new QLineEdit(default_output_folder(settings_));
        output_dir_edit_->setObjectName(QStringLiteral("setupOutputDirEdit"));
        path_row->addWidget(output_dir_edit_, 1);

        auto *browse_btn = new QPushButton(QStringLiteral("Browse..."));
        browse_btn->setObjectName(QStringLiteral("setupBrowseOutputDir"));
        connect(browse_btn, &QPushButton::clicked, this, [this]() {
            const QString start = output_dir_edit_->text().trimmed().isEmpty()
                                      ? default_music_folder()
                                      : output_dir_edit_->text().trimmed();
            const QString picked = QFileDialog::getExistingDirectory(this, QStringLiteral("Select default output folder"), start);
            if (!picked.isEmpty()) {
                output_dir_edit_->setText(QDir::toNativeSeparators(picked));
            }
        });
        path_row->addWidget(browse_btn);
        vbox->addLayout(path_row);
        cards->addWidget(card);
    }

    /* Card 2: Appearance & Native Wayland Translucency */
    {
        auto [card, vbox] = make_setup_card(QStringLiteral("2. Appearance && Wayland Compositor Style"));
        auto *form = new QFormLayout();
        theme_combo_ = new QComboBox();
        theme_combo_->setObjectName(QStringLiteral("setupColorTheme"));
        theme_combo_->addItem(QStringLiteral("Use system setting"), QStringLiteral("system"));
        theme_combo_->addItem(QStringLiteral("Dark Aero Glass"), QStringLiteral("dark"));
        theme_combo_->addItem(QStringLiteral("Light Aero Glass"), QStringLiteral("light"));
        form->addRow(QStringLiteral("Color theme"), theme_combo_);
        vbox->addLayout(form);

        aero_checkbox_ = new QCheckBox(QStringLiteral("Windows 7 Aero Glass chrome (uncheck for flat modern chrome)"));
        aero_checkbox_->setObjectName(QStringLiteral("setupAeroTheme"));
        aero_checkbox_->setChecked(true);
        vbox->addWidget(aero_checkbox_);

        wayland_opacity_checkbox_ = new QCheckBox(QStringLiteral("Enable client-rendered Wayland window translucency (Aero alpha)"));
        wayland_opacity_checkbox_->setObjectName(QStringLiteral("setupWaylandOpacity"));
        wayland_opacity_checkbox_->setChecked(false);
        vbox->addWidget(wayland_opacity_checkbox_);

        opacity_label_ = new QLabel(QStringLiteral("Window opacity: 94%"));
        vbox->addWidget(opacity_label_);
        opacity_slider_ = new QSlider(Qt::Horizontal);
        opacity_slider_->setObjectName(QStringLiteral("setupOpacitySlider"));
        opacity_slider_->setRange(60, 100);
        opacity_slider_->setValue(94);
        opacity_slider_->setEnabled(false);
        vbox->addWidget(opacity_slider_);

        connect(theme_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            refresh_dialog_theme();
        });
        connect(aero_checkbox_, &QCheckBox::toggled, this, [this](bool) {
            refresh_dialog_theme();
        });
        connect(wayland_opacity_checkbox_, &QCheckBox::toggled, this, [this](bool checked) {
            opacity_slider_->setEnabled(checked);
        });
        connect(opacity_slider_, &QSlider::valueChanged, this, [this](int val) {
            opacity_label_->setText(QStringLiteral("Window opacity: %1%").arg(val));
        });
        cards->addWidget(card);
    }

    /* Card 3: Audio Output & Bit-Perfect ALSA Routing */
    {
        auto [card, vbox] = make_setup_card(QStringLiteral("3. Audio Output && Bit-Perfect Hardware Policy"));
        auto *dev_row = new QHBoxLayout();
        audio_device_combo_ = new QComboBox();
        audio_device_combo_->setObjectName(QStringLiteral("setupAudioDevice"));
        dev_row->addWidget(audio_device_combo_, 1);

        auto *refresh_btn = new QPushButton(QStringLiteral("Refresh audio devices"));
        refresh_btn->setObjectName(QStringLiteral("setupRefreshAudioDevices"));
        connect(refresh_btn, &QPushButton::clicked, this, &LinuxFirstRunSetupDialog::refresh_audio_endpoints);
        dev_row->addWidget(refresh_btn);
        vbox->addLayout(dev_row);

        bitperfect_alsa_checkbox_ = new QCheckBox(QStringLiteral("Bit-perfect output (direct ALSA hardware — bypasses software volume && EQ)"));
        bitperfect_alsa_checkbox_->setObjectName(QStringLiteral("setupBitPerfectAlsa"));
        bitperfect_alsa_checkbox_->setChecked(false);
        vbox->addWidget(bitperfect_alsa_checkbox_);

        audio_route_note_ = new QLabel();
        audio_route_note_->setWordWrap(true);
        vbox->addWidget(audio_route_note_);

        connect(audio_device_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            update_audio_exclusive_state();
        });
        connect(bitperfect_alsa_checkbox_, &QCheckBox::toggled, this, [this](bool) {
            update_audio_exclusive_state();
        });
        refresh_audio_endpoints();
        cards->addWidget(card);
    }

    /* Card 4: V6 Lossless Encoder & Optical CD Defaults */
    {
        auto [card, vbox] = make_setup_card(QStringLiteral("4. V6 Lossless Encoder && Optical CD Defaults"));
        auto *form = new QFormLayout();
        encoder_backend_combo_ = new QComboBox();
        encoder_backend_combo_->setObjectName(QStringLiteral("setupEncoderBackend"));
        for (const auto &spec : encoder_backend_specs()) {
            encoder_backend_combo_->addItem(spec.label, spec.id);
        }
        const int def_idx = encoder_backend_combo_->findData(QString::fromLatin1(ZLAF_BACKEND_V6_STANDARD));
        if (def_idx >= 0) encoder_backend_combo_->setCurrentIndex(def_idx);
        form->addRow(QStringLiteral("Default .7ZLAF encoder"), encoder_backend_combo_);
        vbox->addLayout(form);

        encoder_budget_note_ = new QLabel();
        encoder_budget_note_->setWordWrap(true);
        vbox->addWidget(encoder_budget_note_);
        connect(encoder_backend_combo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
            update_encoder_budget_label();
        });
        update_encoder_budget_label();

        cd_autoload_checkbox_ = new QCheckBox(QStringLiteral("Automatically load inserted audio CDs into Media Player queue (never auto-plays)"));
        cd_autoload_checkbox_->setObjectName(QStringLiteral("setupCdAutoLoad"));
        cd_autoload_checkbox_->setChecked(true);
        vbox->addWidget(cd_autoload_checkbox_);

        cd_online_meta_checkbox_ = new QCheckBox(QStringLiteral("Automatically look up CD TOC metadata and cover art online over HTTPS"));
        cd_online_meta_checkbox_->setObjectName(QStringLiteral("setupCdOnlineMetadata"));
        cd_online_meta_checkbox_->setChecked(true);
        vbox->addWidget(cd_online_meta_checkbox_);
        cards->addWidget(card);
    }

    /* Card 5: Linux Desktop Launcher & .7ZLAF MIME Integration */
    {
        auto [card, vbox] = make_setup_card(QStringLiteral("5. Desktop Launcher && .7ZLAF File Association"));
        const bool in_flatpak = !qEnvironmentVariableIsEmpty("FLATPAK_ID");
        xdg_integration_checkbox_ = new QCheckBox(
            QStringLiteral("Install user application menu shortcut (.desktop) and .7ZLAF MIME association in ~/.local/share")
        );
        xdg_integration_checkbox_->setObjectName(QStringLiteral("setupXdgDesktopIntegration"));
        xdg_integration_checkbox_->setChecked(!in_flatpak);
        xdg_integration_checkbox_->setEnabled(!in_flatpak);
        vbox->addWidget(xdg_integration_checkbox_);

        xdg_integration_note_ = new QLabel(
            in_flatpak
                ? QStringLiteral("Running inside Flatpak (%1): desktop launcher and MIME entries are managed automatically by Flatpak.")
                      .arg(qEnvironmentVariable("FLATPAK_ID"))
                : QStringLiteral("Recommended for AppImage and standalone native builds so .7ZLAF files show the 7ZLAF Studio icon and open directly on double-click.")
        );
        xdg_integration_note_->setWordWrap(true);
        vbox->addWidget(xdg_integration_note_);
        cards->addWidget(card);
    }

    cards->addStretch();
    scroll->setWidget(content);
    outer->addWidget(scroll, 1);

    /* Bottom Action Bar */
    auto *footer = new QFrame();
    footer->setObjectName(QStringLiteral("toolbar"));
    auto *footer_row = new QHBoxLayout(footer);
    footer_row->setContentsMargins(16, 10, 16, 10);

    auto *skip_btn = new QPushButton(QStringLiteral("Skip (Use defaults)"));
    skip_btn->setObjectName(QStringLiteral("setupUseDefaultsButton"));
    connect(skip_btn, &QPushButton::clicked, this, &LinuxFirstRunSetupDialog::skip_with_defaults);
    footer_row->addWidget(skip_btn);

    footer_row->addStretch();

    auto *finish_btn = new QPushButton(QStringLiteral("Save && Start 7ZLAF Studio"));
    finish_btn->setObjectName(QStringLiteral("setupFinishButton"));
    finish_btn->setDefault(true);
    connect(finish_btn, &QPushButton::clicked, this, &LinuxFirstRunSetupDialog::apply_selected_settings);
    footer_row->addWidget(finish_btn);
    outer->addWidget(footer);

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    connect(QApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this](Qt::ColorScheme) {
        refresh_dialog_theme();
    });
#endif
    refresh_dialog_theme();
}

bool LinuxFirstRunSetupDialog::is_effective_dark_theme() const {
    const QString pref = theme_combo_ ? theme_combo_->currentData().toString() : QStringLiteral("system");
    if (pref == QStringLiteral("dark")) return true;
    if (pref == QStringLiteral("light")) return false;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    return QApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
#else
    return QApplication::palette().color(QPalette::Window).lightness() < 128;
#endif
}

void LinuxFirstRunSetupDialog::refresh_dialog_theme() {
    const bool dark = is_effective_dark_theme();
    const bool aero = !aero_checkbox_ || aero_checkbox_->isChecked();
    QString style = QString::fromLatin1(kStyleLight);
    if (dark) style += QString::fromLatin1(kStyleDark);
    if (!aero) style += QString::fromLatin1(dark ? kStyleFlatDark : kStyleFlatLight);
    setStyleSheetIfChanged(this, style);
}

void LinuxFirstRunSetupDialog::refresh_audio_endpoints() {
    const QString prev_key = audio_device_combo_->currentData().toString();
    const std::vector<AudioEndpointChoice> hw_list = enumerate_audio_endpoints();
    endpoints_.clear();
    endpoints_.push_back(AudioEndpointChoice{
        QString(),
        QStringLiteral("System Default (Shared)"),
        QString(),
        false,
        true,
        48000,
        2
    });
    for (const auto &d : hw_list) {
        if (d.key.isEmpty()) continue;
        endpoints_.push_back(d);
    }

    QSignalBlocker blocker(audio_device_combo_);
    audio_device_combo_->clear();
    int restore_idx = 0;
    for (size_t i = 0; i < endpoints_.size(); ++i) {
        const auto &ep = endpoints_[i];
        const QString lbl = (ep.key.isEmpty() || ep.host_api.isEmpty())
                                ? ep.name
                                : QStringLiteral("%1 (%2)").arg(ep.name, ep.host_api);
        audio_device_combo_->addItem(lbl, ep.key);
        if (!prev_key.isEmpty() && ep.key == prev_key) {
            restore_idx = static_cast<int>(i);
        }
    }
    audio_device_combo_->setCurrentIndex(restore_idx);
    update_audio_exclusive_state();
}

void LinuxFirstRunSetupDialog::update_audio_exclusive_state() {
    const int idx = audio_device_combo_->currentIndex();
    const bool can_excl = (idx >= 0 && static_cast<size_t>(idx) < endpoints_.size())
                              ? endpoints_[static_cast<size_t>(idx)].supports_exclusive
                              : false;
    if (!can_excl && bitperfect_alsa_checkbox_->isChecked()) {
        QSignalBlocker b(bitperfect_alsa_checkbox_);
        bitperfect_alsa_checkbox_->setChecked(false);
    }
    bitperfect_alsa_checkbox_->setEnabled(can_excl);

    if (can_excl && bitperfect_alsa_checkbox_->isChecked()) {
        audio_route_note_->setText(QStringLiteral(
            "Direct ALSA hardware mode selected: negotiates exact source sample rate and integer PCM without resampling, "
            "bypasses software volume and 10-band EQ, and fails closed without silent fallback if the DAC is busy."
        ));
    } else if (can_excl) {
        audio_route_note_->setText(QStringLiteral(
            "Selected endpoint supports direct ALSA hardware output. Leave unchecked for shared desktop mixing (not bit-perfect), "
            "or enable bit-perfect mode above (lower hardware DAC volume first)."
        ));
    } else {
        audio_route_note_->setText(QStringLiteral(
            "Shared desktop PipeWire / PulseAudio route selected (OS mixer active; not bit-perfect). "
            "Select a direct ALSA hw:CARD=...,DEV=... endpoint above to enable bit-perfect hardware mode."
        ));
    }
}

void LinuxFirstRunSetupDialog::update_encoder_budget_label() {
    const QString bid = encoder_backend_combo_->currentData().toString();
    encoder_budget_note_->setText(format_encoder_budget_notice(bid));
}

void LinuxFirstRunSetupDialog::install_user_xdg_integration(const QString &xdg_data_home) const {
    if (xdg_data_home.trimmed().isEmpty()) return;

    const QDir base(xdg_data_home);
    const QString apps_dir = base.filePath(QStringLiteral("applications"));
    const QString icons_dir = base.filePath(QStringLiteral("icons/hicolor/256x256/apps"));
    const QString mime_dir = base.filePath(QStringLiteral("mime/packages"));
    QDir().mkpath(apps_dir);
    QDir().mkpath(icons_dir);
    QDir().mkpath(mime_dir);

    const QString icon_dst = QDir(icons_dir).filePath(QStringLiteral("com.github.TenPandaBNM.ZLAFStudio.png"));
    QPixmap icon_px(QStringLiteral(":/assets/7zlaf-studio-icon.png"));
    if (!icon_px.isNull()) {
        icon_px.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(icon_dst, "PNG");
    }

    QString exec_target = qEnvironmentVariable("APPIMAGE").trimmed();
    if (exec_target.isEmpty()) {
        exec_target = QCoreApplication::applicationFilePath();
    }
    exec_target.replace(QLatin1Char('"'), QStringLiteral("\\\""));

    const QString desktop_path = QDir(apps_dir).filePath(QStringLiteral("com.github.TenPandaBNM.ZLAFStudio.desktop"));
    QFile df(desktop_path);
    if (df.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        const QString desktop_body = QStringLiteral(
            "[Desktop Entry]\n"
            "Type=Application\n"
            "Version=1.0\n"
            "Name=7ZLAF Studio\n"
            "GenericName=Lossless Audio Player & CD Ripper\n"
            "Comment=Play, rip and encode lossless .7ZLAF audio on native Wayland\n"
            "Exec=\"%1\" %F\n"
            "Icon=com.github.TenPandaBNM.ZLAFStudio\n"
            "Terminal=false\n"
            "Categories=AudioVideo;Audio;Player;Recorder;\n"
            "MimeType=application/x-7zlaf;audio/x-7zlaf;audio/flac;audio/wav;audio/mpeg;audio/ogg;\n"
            "StartupWMClass=com.github.TenPandaBNM.ZLAFStudio\n"
        ).arg(exec_target);
        df.write(desktop_body.toUtf8());
        df.close();
        df.setPermissions(df.permissions() | QFileDevice::ExeOwner);
    }

    const QString mime_xml_path = QDir(mime_dir).filePath(QStringLiteral("com.github.TenPandaBNM.ZLAFStudio.xml"));
    QFile mf(mime_xml_path);
    if (mf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        static constexpr const char *kMimeXml =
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
        mf.write(kMimeXml);
        mf.close();
    }
}

void LinuxFirstRunSetupDialog::apply_selected_settings() {
    if (settings_) {
        const QString raw_out = output_dir_edit_->text().trimmed();
        if (!raw_out.isEmpty() && QDir::isAbsolutePath(raw_out)) {
            settings_->setValue(QStringLiteral("setup/default_output_dir"), QDir::cleanPath(raw_out));
        }

        settings_->setValue(QStringLiteral("appearance/theme"), theme_combo_->currentData().toString());
        settings_->setValue(QStringLiteral("placeholders/aero_theme_var"), aero_checkbox_->isChecked());
        settings_->setValue(QStringLiteral("glass/enabled"), wayland_opacity_checkbox_->isChecked());
        settings_->setValue(QStringLiteral("glass/opacity"), opacity_slider_->value());

        const int aidx = audio_device_combo_->currentIndex();
        if (aidx >= 0 && static_cast<size_t>(aidx) < endpoints_.size()) {
            const auto &ep = endpoints_[static_cast<size_t>(aidx)];
#ifdef _WIN32
            settings_->setValue(QStringLiteral("audio/windows_device"), ep.key);
#else
            settings_->setValue(QStringLiteral("audio/linux_device"), ep.key);
#endif
            settings_->setValue(QStringLiteral("audio/exclusive"), ep.supports_exclusive && bitperfect_alsa_checkbox_->isChecked());
        }

        settings_->setValue(QStringLiteral("conversion/encoder_backend"), encoder_backend_combo_->currentData().toString());
        settings_->setValue(QStringLiteral("placeholders/cd_auto_load_var"), cd_autoload_checkbox_->isChecked());
        settings_->setValue(QStringLiteral("cd/auto_online_metadata"), cd_online_meta_checkbox_->isChecked());

        if (xdg_integration_checkbox_->isEnabled() && xdg_integration_checkbox_->isChecked()) {
            install_user_xdg_integration(resolve_linux_xdg_data_home(override_xdg_data_home_));
            settings_->setValue(QStringLiteral("setup/xdg_desktop_installed"), true);
        }

        settings_->setValue(QStringLiteral("setup/initial_setup_completed"), true);
        settings_->sync();
    }
    accept();
}

void LinuxFirstRunSetupDialog::skip_with_defaults() {
    if (settings_) {
        settings_->setValue(QStringLiteral("setup/initial_setup_completed"), true);
        settings_->sync();
    }
    accept();
}

void LinuxFirstRunSetupDialog::reject() {
    if (settings_) {
        settings_->setValue(QStringLiteral("setup/initial_setup_completed"), true);
        settings_->sync();
    }
    QDialog::reject();
}

} // namespace zlaf::qt
