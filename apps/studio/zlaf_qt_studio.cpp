#include "zlaf_qt_setup.hpp"
#include "zlaf_qt_styles.hpp"
#include "zlaf_qt_window.hpp"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QPainter>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#if defined(_WIN32)
#include <Windows.h>
#endif

namespace {

#if defined(_WIN32)
void pin_windows_portable_dll_search(const char *argv0) {
    if (argv0 == nullptr || argv0[0] == '\0') {
        return;
    }
    const QString app_dir = QFileInfo(QString::fromLocal8Bit(argv0)).absolutePath();
    const std::wstring wide = app_dir.toStdWString();
    SetDllDirectoryW(wide.c_str());
}
#endif

bool prepare_linux_wayland_environment(int argc, char *argv[]) {
#if defined(__linux__) && !defined(__ANDROID__)
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--self-test") == 0 || std::strcmp(argv[i], "--dump-screenshots") == 0) {
            if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) {
                qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));
            }
            return true;
        }
    }
    const QByteArray cur_qpa = qgetenv("QT_QPA_PLATFORM").trimmed().toLower();
    for (const QByteArray &entry : cur_qpa.split(';')) {
        const QByteArray tok = entry.trimmed();
        if (tok == QByteArrayLiteral("xcb") || tok.startsWith(QByteArrayLiteral("xcb:"))) {
            std::fprintf(stderr, "7ZLAF Studio Linux Qt build targets native Wayland only; X11/XWayland fallback (QT_QPA_PLATFORM=%s) is disabled.\n", cur_qpa.constData());
            return false;
        }
    }
    if (qgetenv("WAYLAND_DISPLAY").trimmed().isEmpty() && cur_qpa != QByteArrayLiteral("offscreen")) {
        std::fprintf(stderr, "7ZLAF Studio requires an active Wayland session (WAYLAND_DISPLAY is unset); refusing silent X11/XWayland fallback.\n");
        return false;
    }
    if (cur_qpa.isEmpty()) {
        qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("wayland"));
    }
    return true;
#else
    (void)argc;
    (void)argv;
    return true;
#endif
}

int run_self_test(zlaf::qt::PreviewWindow &win) {
    win.show();
    QApplication::processEvents();

    /* Exercise all 6 primary navigation pages */
    for (int page = 0; page < 6; ++page) {
        win.select_page_index(page);
        QApplication::processEvents();
    }
    win.select_page_index(0);

    /* Exercise responsive 2-column (<1120 vs >=1120) layout */
    win.resize(980, 760);
    QApplication::processEvents();
    win.resize(1200, 800);
    QApplication::processEvents();

    /* Exercise all 8 Settings tabs and trial every control one-by-one */
    auto *sdlg = win.settings_dialog();
    auto *stabs = win.settings_tabs();
    if (!sdlg || !stabs || stabs->count() != 8) {
        std::fprintf(stderr, "SELF-TEST FAILED: expected 8 Settings tabs, got %d\n", stabs ? stabs->count() : -1);
        return 1;
    }
    sdlg->show();
    for (int t = 0; t < stabs->count(); ++t) {
        stabs->setCurrentIndex(t);
        QApplication::processEvents();
    }

    int toggled_checks = 0;
    int cycled_combos = 0;
    int nudged_sliders = 0;
    for (int t = 0; t < stabs->count(); ++t) {
        stabs->setCurrentIndex(t);
        QApplication::processEvents();
        QWidget *page = stabs->widget(t);
        if (!page) continue;

        const auto checks = page->findChildren<QCheckBox *>();
        for (QCheckBox *chk : checks) {
            if (!chk || !chk->isEnabled() || !chk->isVisible()) continue;
            const bool was = chk->isChecked();
            chk->setChecked(!was);
            QApplication::processEvents();
            chk->setChecked(was);
            QApplication::processEvents();
            ++toggled_checks;
        }

        const auto combos = page->findChildren<QComboBox *>();
        for (QComboBox *cb : combos) {
            if (!cb || !cb->isEnabled() || cb->count() <= 0) continue;
            const int was = cb->currentIndex();
            for (int i = 0; i < cb->count(); ++i) {
                cb->setCurrentIndex(i);
                QApplication::processEvents();
            }
            cb->setCurrentIndex(was >= 0 ? was : 0);
            QApplication::processEvents();
            ++cycled_combos;
        }

        const auto sliders = page->findChildren<QSlider *>();
        for (QSlider *sl : sliders) {
            if (!sl || !sl->isEnabled()) continue;
            const int was = sl->value();
            const int lo = sl->minimum();
            const int hi = sl->maximum();
            sl->setValue(lo);
            QApplication::processEvents();
            sl->setValue(hi);
            QApplication::processEvents();
            sl->setValue(was);
            QApplication::processEvents();
            ++nudged_sliders;
        }
    }

    /* Safe System info Detect + Diagnostics clear (no Reset confirm) */
    if (auto *detect = sdlg->findChild<QPushButton *>(QStringLiteral("detectSystemInfo"))) {
        stabs->setCurrentIndex(stabs->count() - 1);
        QApplication::processEvents();
        detect->click();
        for (int i = 0; i < 50; ++i) {
            QApplication::processEvents();
            QThread::msleep(20);
        }
    }
    if (auto *clr = sdlg->findChild<QPushButton *>(QStringLiteral("clearDiagnosticsLog"))) {
        clr->click();
        QApplication::processEvents();
    }

    std::printf(
        "SELF-TEST: settings controls exercised (checkboxes=%d combos=%d sliders=%d)\n",
        toggled_checks,
        cycled_combos,
        nudged_sliders
    );
    std::fflush(stdout);
    if (toggled_checks < 20) {
        std::fprintf(stderr, "SELF-TEST FAILED: expected to toggle many Settings checkboxes, got %d\n", toggled_checks);
        return 1;
    }
    sdlg->close();

    /* Exercise About & Full Change Log dialogs */
    auto *about = win.create_about_dialog_instance();
    about->show();
    QApplication::processEvents();
    auto *clog = win.create_changelog_dialog_instance(about);
    if (!clog) {
        std::fprintf(stderr, "SELF-TEST FAILED: bundled full-changelog.html resource missing\n");
        return 1;
    }
    clog->show();
    QApplication::processEvents();
    clog->close();
    delete clog;

    /* Every About page must disclose licences: summary label + full-text viewer */
    auto *lic_label = about->findChild<QLabel *>(QStringLiteral("aboutLicenses"));
    if (!lic_label || !lic_label->text().contains(QStringLiteral("LGPL")) ||
        !lic_label->text().contains(QStringLiteral("0BSD")) || !lic_label->text().contains(QStringLiteral("MIT"))) {
        std::fprintf(stderr, "SELF-TEST FAILED: About dialog does not disclose licences\n");
        return 1;
    }
    if (!about->findChild<QPushButton *>(QStringLiteral("viewLicenseTexts"))) {
        std::fprintf(stderr, "SELF-TEST FAILED: About dialog is missing the full licence texts button\n");
        return 1;
    }
    auto *lic_dialog = win.create_licenses_dialog_instance(about);
    auto *lic_selector = lic_dialog->findChild<QComboBox *>(QStringLiteral("licenseSelector"));
    auto *lic_browser = lic_dialog->findChild<QTextBrowser *>(QStringLiteral("licenseText"));
    if (!lic_selector || !lic_browser || lic_selector->count() < 7) {
        std::fprintf(stderr, "SELF-TEST FAILED: licence text viewer is incomplete\n");
        return 1;
    }
    lic_dialog->show();
    for (int i = 0; i < lic_selector->count(); ++i) {
        lic_selector->setCurrentIndex(i);
        QApplication::processEvents();
        if (lic_browser->toPlainText().trimmed().size() < 100) {
            std::fprintf(stderr, "SELF-TEST FAILED: bundled licence text '%s' is empty\n", qPrintable(lic_selector->itemText(i)));
            return 1;
        }
    }
    lic_selector->setCurrentIndex(lic_selector->findText(QStringLiteral("GNU LGPL v3.0 (Qt 6)")));
    QApplication::processEvents();
    if (!lic_browser->toPlainText().contains(QStringLiteral("GNU LESSER GENERAL PUBLIC LICENSE"))) {
        std::fprintf(stderr, "SELF-TEST FAILED: LGPL-3.0 text not bundled in executable\n");
        return 1;
    }
    lic_dialog->close();
    delete lic_dialog;
    about->close();
    delete about;

    /* Exercise Portrait Mini Player (1:2) & Frameless Full Screen Now Playing */
    win.open_mini_player();
    QApplication::processEvents();
    win.mini_player()->close();

    win.open_full_screen();
    QApplication::processEvents();
    win.full_screen_player()->close();

    /* Exercise Linux First-Run Setup window (fresh-install detection, upgrade non-interference, and XDG launcher output) */
    {
        QTemporaryDir setup_tmp;
        if (!setup_tmp.isValid()) {
            std::fprintf(stderr, "SELF-TEST FAILED: could not create temporary directory for first-run setup test\n");
            return 1;
        }
        QSettings fresh_cfg(setup_tmp.filePath(QStringLiteral("fresh_linux.ini")), QSettings::IniFormat);
        if (!zlaf::qt::should_show_linux_initial_setup(fresh_cfg, true)) {
            std::fprintf(stderr, "SELF-TEST FAILED: should_show_linux_initial_setup(force=true) returned false\n");
            return 1;
        }
#if defined(__linux__) && !defined(__ANDROID__)
        if (!zlaf::qt::should_show_linux_initial_setup(fresh_cfg, false)) {
            std::fprintf(stderr, "SELF-TEST FAILED: fresh Linux QSettings did not trigger initial setup\n");
            return 1;
        }
#endif
        const QString xdg_dir = setup_tmp.filePath(QStringLiteral("xdg_data"));
        const QString custom_out = setup_tmp.filePath(QStringLiteral("custom_rips"));
        zlaf::qt::LinuxFirstRunSetupDialog setup_dlg(&fresh_cfg, xdg_dir);
        setup_dlg.show();
        QApplication::processEvents();
        setup_dlg.output_dir_edit()->setText(custom_out);
        const int dark_idx = setup_dlg.theme_combo()->findData(QStringLiteral("dark"));
        if (dark_idx >= 0) setup_dlg.theme_combo()->setCurrentIndex(dark_idx);
        const int high_idx = setup_dlg.encoder_backend_combo()->findData(QString::fromLatin1(ZLAF_BACKEND_V6_HIGH));
        if (high_idx >= 0) setup_dlg.encoder_backend_combo()->setCurrentIndex(high_idx);
        setup_dlg.cd_autoload_checkbox()->setChecked(false);
        setup_dlg.apply_selected_settings();
        QApplication::processEvents();

        if (!fresh_cfg.value(QStringLiteral("setup/initial_setup_completed"), false).toBool() ||
            fresh_cfg.value(QStringLiteral("appearance/theme")).toString() != QStringLiteral("dark") ||
            fresh_cfg.value(QStringLiteral("conversion/encoder_backend")).toString() != QString::fromLatin1(ZLAF_BACKEND_V6_HIGH) ||
            fresh_cfg.value(QStringLiteral("placeholders/cd_auto_load_var"), true).toBool() != false ||
            zlaf::qt::default_output_folder(&fresh_cfg) != QDir::toNativeSeparators(QDir::cleanPath(custom_out))) {
            std::fprintf(stderr, "SELF-TEST FAILED: LinuxFirstRunSetupDialog did not persist selected defaults\n");
            return 1;
        }
        if (qEnvironmentVariableIsEmpty("FLATPAK_ID")) {
            const QString desktop_file = QDir(xdg_dir).filePath(QStringLiteral("applications/com.github.TenPandaBNM.ZLAFStudio.desktop"));
            const QString mime_file = QDir(xdg_dir).filePath(QStringLiteral("mime/packages/com.github.TenPandaBNM.ZLAFStudio.xml"));
            if (!QFileInfo::exists(desktop_file) || !QFileInfo::exists(mime_file)) {
                std::fprintf(stderr, "SELF-TEST FAILED: LinuxFirstRunSetupDialog did not write user XDG .desktop or MIME XML\n");
                return 1;
            }
        }
        if (zlaf::qt::should_show_linux_initial_setup(fresh_cfg, false)) {
            std::fprintf(stderr, "SELF-TEST FAILED: completed setup triggered should_show_linux_initial_setup again\n");
            return 1;
        }

        QSettings upgrade_cfg(setup_tmp.filePath(QStringLiteral("upgrade_linux.ini")), QSettings::IniFormat);
        upgrade_cfg.setValue(QStringLiteral("appearance/theme"), QStringLiteral("light"));
        if (zlaf::qt::should_show_linux_initial_setup(upgrade_cfg, false) ||
            upgrade_cfg.value(QStringLiteral("appearance/theme")).toString() != QStringLiteral("light")) {
            std::fprintf(stderr, "SELF-TEST FAILED: simulated upgrade QSettings was not preserved silently\n");
            return 1;
        }

#if defined(_WIN32)
        /* Exercise Windows MSI installer initial defaults seeding & non-overwrite of existing user preferences */
        QSettings msi_fresh_cfg(setup_tmp.filePath(QStringLiteral("msi_fresh.ini")), QSettings::IniFormat);
        const QString msi_out = QDir::cleanPath(setup_tmp.filePath(QStringLiteral("msi_rips")));
        QMap<QString, QString> msi_vals;
        msi_vals.insert(QStringLiteral("OutputDirectory"), msi_out);
        msi_vals.insert(QStringLiteral("DefaultColorTheme"), QStringLiteral("dark"));
        msi_vals.insert(QStringLiteral("DefaultEncoderMode"), QString::fromLatin1(ZLAF_BACKEND_V6_POTATO));
        msi_vals.insert(QStringLiteral("DefaultCdAutoLoad"), QStringLiteral("0"));
        msi_vals.insert(QStringLiteral("DefaultOnlineArt"), QStringLiteral("0"));
        zlaf::qt::apply_windows_installer_initial_defaults(msi_fresh_cfg, msi_vals);
        if (msi_fresh_cfg.value(QStringLiteral("setup/default_output_dir")).toString() != msi_out ||
            msi_fresh_cfg.value(QStringLiteral("appearance/theme")).toString() != QStringLiteral("dark") ||
            msi_fresh_cfg.value(QStringLiteral("conversion/encoder_backend")).toString() != QString::fromLatin1(ZLAF_BACKEND_V6_POTATO) ||
            msi_fresh_cfg.value(QStringLiteral("placeholders/cd_auto_load_var"), true).toBool() != false ||
            msi_fresh_cfg.value(QStringLiteral("cd/auto_online_metadata"), true).toBool() != false) {
            std::fprintf(stderr, "SELF-TEST FAILED: apply_windows_installer_initial_defaults did not seed unset QSettings keys\n");
            return 1;
        }

        QSettings msi_existing_cfg(setup_tmp.filePath(QStringLiteral("msi_existing.ini")), QSettings::IniFormat);
        const QString user_out = QDir::cleanPath(setup_tmp.filePath(QStringLiteral("user_rips")));
        msi_existing_cfg.setValue(QStringLiteral("setup/default_output_dir"), user_out);
        msi_existing_cfg.setValue(QStringLiteral("appearance/theme"), QStringLiteral("light"));
        msi_existing_cfg.setValue(QStringLiteral("conversion/encoder_backend"), QString::fromLatin1(ZLAF_BACKEND_V6_HIGH));
        msi_existing_cfg.setValue(QStringLiteral("placeholders/cd_auto_load_var"), true);
        msi_existing_cfg.setValue(QStringLiteral("cd/auto_online_metadata"), true);
        zlaf::qt::apply_windows_installer_initial_defaults(msi_existing_cfg, msi_vals);
        if (msi_existing_cfg.value(QStringLiteral("setup/default_output_dir")).toString() != user_out ||
            msi_existing_cfg.value(QStringLiteral("appearance/theme")).toString() != QStringLiteral("light") ||
            msi_existing_cfg.value(QStringLiteral("conversion/encoder_backend")).toString() != QString::fromLatin1(ZLAF_BACKEND_V6_HIGH) ||
            msi_existing_cfg.value(QStringLiteral("placeholders/cd_auto_load_var"), false).toBool() != true ||
            msi_existing_cfg.value(QStringLiteral("cd/auto_online_metadata"), false).toBool() != true) {
            std::fprintf(stderr, "SELF-TEST FAILED: apply_windows_installer_initial_defaults overwrote pre-existing user preferences\n");
            return 1;
        }
#else
        std::printf("SELF-TEST: skipping Windows MSI installer QSettings seeding assertions on non-Windows\n");
#endif
    }

    /* Exercise batch override_tags toggle gating on Batch Converter page */
    if (auto *batch_page = win.batch_conversion_page()) {
        if (auto *ov_chk = win.placeholder_toggle(QStringLiteral("batch_override_tags_var"))) {
            const bool was_checked = ov_chk->isChecked();
            ov_chk->setChecked(false);
            QApplication::processEvents();
            if (batch_page->artist_edit()->isEnabled() || batch_page->album_edit()->isEnabled() || batch_page->year_edit()->isEnabled()) {
                std::fprintf(stderr, "SELF-TEST FAILED: batch override fields remained enabled when batch_override_tags_var was unchecked\n");
                return 1;
            }
            ov_chk->setChecked(true);
            QApplication::processEvents();
            if (!batch_page->artist_edit()->isEnabled() || !batch_page->album_edit()->isEnabled() || !batch_page->year_edit()->isEnabled()) {
                std::fprintf(stderr, "SELF-TEST FAILED: batch override fields did not enable when batch_override_tags_var was checked\n");
                return 1;
            }
            ov_chk->setChecked(was_checked);
            QApplication::processEvents();
        }
    }

    win.close();
    QApplication::processEvents();
    std::printf("7ZLAF-Studio Qt6 C++23 self-test passed (6 pages, 8 Settings tabs, About, Changelog, Mini Player, Full Screen, First-Run Setup).\n");
    std::fflush(stdout);
    return 0;
}

int run_dump_screenshots(zlaf::qt::PreviewWindow &win, const QString &out_dir_path, const QString &demo_track) {
    QDir out_dir(out_dir_path);
    out_dir.mkpath(QStringLiteral("."));

    win.resize(1200, 800);
    win.show();
    win.refresh_system_info();
    for (int i = 0; i < 10; ++i) {
        QApplication::processEvents();
        QThread::msleep(40);
    }

    if (!demo_track.isEmpty() && QFileInfo::exists(demo_track)) {
        win.open_paths({demo_track}, false);
        for (int i = 0; i < 8; ++i) {
            QApplication::processEvents();
            QThread::msleep(30);
        }
    }

    const std::array<const char *, 6> kPageSlugs = {
        "01_player.png",
        "02_queue.png",
        "03_cd_ripper.png",
        "04_single_track.png",
        "05_batch_converter.png",
        "06_metadata.png"
    };
    for (int p = 0; p < 6; ++p) {
        win.select_page_index(p);
        QApplication::processEvents();
        QThread::msleep(25);
        QApplication::processEvents();
        win.grab().save(out_dir.filePath(QString::fromLatin1(kPageSlugs[static_cast<size_t>(p)])));
    }
    win.select_page_index(0);
    QApplication::processEvents();

    auto *sdlg = win.settings_dialog();
    auto *stabs = win.settings_tabs();
    sdlg->resize(680, 660);
    sdlg->show();
    stabs->setCurrentIndex(0);
    QApplication::processEvents();
    sdlg->grab().save(out_dir.filePath(QStringLiteral("07_settings_appearance.png")));

    stabs->setCurrentIndex(3);
    QApplication::processEvents();
    sdlg->grab().save(out_dir.filePath(QStringLiteral("07b_settings_conversion_benchmark.png")));

    stabs->setCurrentIndex(7);
    for (int i = 0; i < 15; ++i) {
        QApplication::processEvents();
        QThread::msleep(40);
    }
    sdlg->grab().save(out_dir.filePath(QStringLiteral("08_settings_sysinfo.png")));

    auto *about = win.create_about_dialog_instance();
    about->show();
    QApplication::processEvents();
    about->grab().save(out_dir.filePath(QStringLiteral("09_about.png")));
    if (auto *lic_dialog = win.create_licenses_dialog_instance(about)) {
        lic_dialog->show();
        QApplication::processEvents();
        lic_dialog->grab().save(out_dir.filePath(QStringLiteral("14_licenses.png")));
        lic_dialog->close();
        delete lic_dialog;
    }

    auto *clog = win.create_changelog_dialog_instance(about);
    if (clog) {
        clog->show();
        QApplication::processEvents();
        clog->grab().save(out_dir.filePath(QStringLiteral("10_changelog.png")));
        clog->close();
        delete clog;
    }
    about->close();
    delete about;
    sdlg->close();

    win.open_mini_player();
    QApplication::processEvents();
    win.mini_player()->grab().save(out_dir.filePath(QStringLiteral("11_mini_player.png")));
    win.mini_player()->close();

    auto *fs = win.full_screen_player();
    fs->resize(1366, 768);
    fs->show();
    QApplication::processEvents();
    fs->grab().save(out_dir.filePath(QStringLiteral("12_full_screen.png")));
    fs->close();

    {
        QTemporaryDir setup_shot_tmp;
        QSettings setup_shot_cfg(setup_shot_tmp.filePath(QStringLiteral("shot_setup.ini")), QSettings::IniFormat);
        zlaf::qt::LinuxFirstRunSetupDialog setup_dlg(&setup_shot_cfg, setup_shot_tmp.filePath(QStringLiteral("xdg")));
        const int dark_idx = setup_dlg.theme_combo()->findData(QStringLiteral("dark"));
        if (dark_idx >= 0) setup_dlg.theme_combo()->setCurrentIndex(dark_idx);
        setup_dlg.resize(760, 740);
        setup_dlg.show();
        for (int i = 0; i < 6; ++i) {
            QApplication::processEvents();
            QThread::msleep(25);
        }
        setup_dlg.grab().save(out_dir.filePath(QStringLiteral("13_linux_initial_setup.png")));
        setup_dlg.close();
    }

    win.close();
    QApplication::processEvents();
    return 0;
}

} // namespace

int main(int argc, char *argv[]) {
#if defined(_WIN32)
    pin_windows_portable_dll_search(argc > 0 ? argv[0] : nullptr);
#endif
    bool self_test = false;
    bool force_first_run_setup = false;
    QString dump_dir;
    QString demo_track;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--self-test") == 0) {
            self_test = true;
        } else if (std::strcmp(argv[i], "--first-run-setup") == 0) {
            force_first_run_setup = true;
        } else if (std::strcmp(argv[i], "--dump-screenshots") == 0 && i + 1 < argc) {
            dump_dir = QString::fromLocal8Bit(argv[++i]);
        } else if (std::strcmp(argv[i], "--demo-track") == 0 && i + 1 < argc) {
            demo_track = QString::fromLocal8Bit(argv[++i]);
        }
    }

    if (self_test && !qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) {
        bool allow_offscreen = true;
#ifdef _WIN32
        if (argc > 0 && argv[0] != nullptr) {
            const QDir app_dir = QFileInfo(QString::fromLocal8Bit(argv[0])).absoluteDir();
            if (QFileInfo::exists(app_dir.filePath(QStringLiteral("platforms/qwindows.dll")))) {
                // Prefer the deployed qwindows plugin so stale qoffscreen.dll cannot break --self-test.
                allow_offscreen = false;
            }
        }
#endif
        if (allow_offscreen) {
            qputenv("QT_QPA_PLATFORM", QByteArrayLiteral("offscreen"));
        }
    }
    if (!prepare_linux_wayland_environment(argc, argv)) {
        return 2;
    }

    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("7ZLAF Studio"));
    QCoreApplication::setApplicationName(QStringLiteral("Qt Preview"));
#if !defined(_WIN32)
    app.setDesktopFileName(QStringLiteral("com.github.TenPandaBNM.ZLAFStudio"));
#endif

    if (self_test || !dump_dir.isEmpty()) {
        QTemporaryDir temp_cfg;
        QSettings isolated(
            temp_cfg.filePath(QStringLiteral("self_test_settings.ini")),
            QSettings::IniFormat
        );
        /* Match Dark Aero appearance in screenshot dumps when requested */
        if (!dump_dir.isEmpty()) {
            isolated.setValue(QStringLiteral("appearance/theme"), QStringLiteral("dark"));
        }
        int rc = 0;
        {
            zlaf::qt::PreviewWindow window(&isolated);
            if (self_test) {
                rc = run_self_test(window);
            } else {
                rc = run_dump_screenshots(window, dump_dir, demo_track);
            }
        }
        return rc;
    }

    QStringList cli_paths;
    const QStringList app_args = QCoreApplication::arguments();
    for (int i = 1; i < app_args.size(); ++i) {
        QString arg = app_args.at(i).trimmed();
        if (arg.startsWith(QLatin1Char('-'))) continue;
        /* Desktop launchers (AppImage %F / some DEs) may pass file:// URIs. */
        if (arg.startsWith(QStringLiteral("file:"), Qt::CaseInsensitive)) {
            const QUrl url(arg);
            if (url.isLocalFile()) arg = url.toLocalFile();
        }
        if (!arg.isEmpty() && QFileInfo::exists(arg)) {
            cli_paths.push_back(arg);
        }
    }

    QSettings user_settings(QStringLiteral("7ZLAF Studio"), QStringLiteral("Qt Preview"));
    zlaf::qt::apply_windows_installer_initial_defaults(user_settings);
    if (zlaf::qt::should_show_linux_initial_setup(user_settings, force_first_run_setup)) {
        zlaf::qt::LinuxFirstRunSetupDialog setup_dialog(&user_settings);
        setup_dialog.exec();
    }

    zlaf::qt::PreviewWindow window(&user_settings);
    window.show();
    if (!cli_paths.isEmpty()) {
        QTimer::singleShot(0, &window, [&window, cli_paths]() {
            window.open_paths(cli_paths, true);
        });
    }
    /* Settings > System info stays "Not queried..." until the user clicks Detect.
     * CD startup poll runs separately from PreviewWindow::showEvent. */
    return app.exec();
}
