import ast
import os
import sys
from pathlib import Path
import tempfile
import threading
import time
import unittest
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QCoreApplication, QEvent, QRectF, QSettings, Qt, QTimer
from PySide6.QtGui import QColor, QImage, QPainter, QPalette, QPixmap
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication, QBoxLayout, QCheckBox, QLabel, QLineEdit, QMessageBox, QPushButton, QScrollArea, QToolButton, QWidget

from qt_preview import AlbumArt, GlassBackground, HeaderLogo, LEGACY_TOGGLES, PREVIEW_VERSION, PreviewWindow


class StartupTests(unittest.TestCase):
    def test_linux_main_forces_wayland_and_removes_x11_overrides(self):
        with patch("qt_preview.sys.platform", "linux"), patch("qt_preview.sys.argv", ["preview", "-platform", "xcb"]), \
             patch.dict(os.environ, {"DISPLAY": ":0", "QT_QPA_PLATFORM": "xcb", "XDG_RUNTIME_DIR": "/test-runtime", "WAYLAND_DISPLAY": "gamescope-0", "WAYLAND_SOCKET": ""}), \
             patch("linux_runtime.Path.is_socket", return_value=True), patch("linux_runtime.socket.socket"), \
             patch("linux_runtime.socket.AF_UNIX", 1, create=True), \
             patch("qt_preview.QApplication") as app, patch("qt_preview.PreviewWindow") as window, \
             patch("qt_preview.QTimer.singleShot") as schedule:
            from qt_preview import main
            main()
            self.assertEqual(os.environ["QT_QPA_PLATFORM"], "wayland")
            self.assertNotIn("DISPLAY", os.environ)
            app.assert_called_once_with(["preview"])
            window.return_value.show.assert_called_once()
            schedule.assert_called_once_with(0, window.return_value.refresh_system_info)

    def test_windows_main_preserves_arguments_and_environment(self):
        with patch("qt_preview.sys.platform", "win32"), patch("qt_preview.sys.argv", ["preview", "-style", "fusion"]), \
             patch.dict(os.environ, {"QT_QPA_PLATFORM": "windows"}), \
             patch("qt_preview.QApplication") as app, patch("qt_preview.PreviewWindow") as window, \
             patch("qt_preview.QTimer.singleShot") as schedule:
            from qt_preview import main
            main()
            self.assertEqual(os.environ["QT_QPA_PLATFORM"], "windows")
            app.assert_called_once_with(["preview", "-style", "fusion"])
            schedule.assert_called_once_with(0, window.return_value.refresh_system_info)


class PreviewTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        self.initial_windows = set(self.app.topLevelWidgets())
        self.addCleanup(self.cleanup_windows)
        monitor = patch("media_pages.DiscPage.poll_disc")
        monitor.start()
        self.addCleanup(monitor.stop)
        self.audio_monitor_patch = patch("qt_preview.AudioDeviceMonitor.start")
        self.audio_monitor_patch.start()
        self.addCleanup(self.audio_monitor_patch.stop)
        self.directory = tempfile.TemporaryDirectory()
        self.settings = QSettings(os.path.join(self.directory.name, "preview.ini"), QSettings.Format.IniFormat)
        self.window = PreviewWindow(self.settings)
        self.window.disc_page.monitor_timer.stop()

    def tearDown(self):
        self.window.close()
        self.directory.cleanup()

    def cleanup_windows(self):
        for window in self.app.topLevelWidgets():
            if window not in self.initial_windows:
                window.close()
                window.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()

    def test_navigation_selects_all_six_pages(self):
        self.assertEqual(self.window.navigation.count(), 6)
        self.assertEqual(self.window.pages.count(), 6)
        for index in range(6):
            self.window.navigation.setCurrentRow(index)
            self.assertEqual(self.window.pages.currentIndex(), index)
            self.assertEqual([button.isChecked() for button in self.window.tab_buttons], [i == index for i in range(6)])
            self.window.tab_buttons[(index + 1) % 6].click()
            self.assertEqual(self.window.pages.currentIndex(), (index + 1) % 6)

    def test_header_logo_uses_high_resolution_icon_at_each_scale(self):
        logo = self.window.findChild(HeaderLogo, "headerLogo")
        self.assertIsNotNone(logo)
        self.assertEqual((logo.width(), logo.height()), (32, 32))
        self.assertIn((32, 32), [(size.width(), size.height()) for size in logo.icon.availableSizes()])
        self.assertIn((64, 64), [(size.width(), size.height()) for size in logo.icon.availableSizes()])
        sample = HeaderLogo(logo.icon)
        sample.setAttribute(Qt.WidgetAttribute.WA_TranslucentBackground)
        sample.show()
        self.app.processEvents()
        image = sample.grab().toImage().convertToFormat(QImage.Format.Format_ARGB32_Premultiplied)
        ratio = image.devicePixelRatio()
        expected = QImage(image.size(), image.format())
        expected.setDevicePixelRatio(ratio)
        expected.fill(Qt.GlobalColor.transparent)
        painter = QPainter(expected)
        logo.icon.paint(painter, sample.rect())
        painter.end()
        self.assertEqual(image, expected)
        low_resolution = logo.icon.pixmap(16, 16).scaled(image.size(), Qt.AspectRatioMode.KeepAspectRatio, Qt.TransformationMode.SmoothTransformation).toImage()
        low_resolution = low_resolution.convertToFormat(image.format())
        low_resolution.setDevicePixelRatio(ratio)
        self.assertNotEqual(image, low_resolution)
        sample.close()

    def test_selected_navigation_uses_glossy_visual_state(self):
        self.window.show()
        self.window.navigation.setCurrentRow(0)
        self.app.processEvents()
        tab = self.window.tab_buttons[0]
        selected = tab.grab().toImage()
        x = selected.width() - 6
        top = selected.pixelColor(x, 5)
        bottom = selected.pixelColor(x, selected.height() - 6)
        self.assertNotEqual(top, bottom)
        self.window.navigation.setCurrentRow(1)
        self.app.processEvents()
        unselected = tab.grab().toImage()
        self.assertNotEqual(bottom, unselected.pixelColor(x, unselected.height() - 6))

    def test_dialog_button_states_in_light_and_dark_themes(self):
        self.window.show()
        self.window.open_settings()
        button = QPushButton("Example", self.window.settings_dialog)
        button.resize(100, 30)
        button.show()
        colors = []
        for theme in ("light", "dark"):
            self.window.theme_combo.setCurrentIndex(self.window.theme_combo.findData(theme))
            button.setEnabled(True)
            button.setFocus()
            self.app.processEvents()
            focused = button.grab().toImage().pixelColor(8, 8)
            button.setEnabled(False)
            self.app.processEvents()
            disabled = button.grab().toImage().pixelColor(8, 8)
            self.assertNotEqual(focused, disabled)
            colors.append(disabled)
        self.assertNotEqual(colors[0], colors[1])
        button.close()

    def test_toggle_and_menu_states_follow_light_and_dark_themes(self):
        from PySide6.QtWidgets import QMenu
        self.window.show()
        self.window.open_settings()
        toggle = self.window.placeholder_toggles["aero_fx_var"]
        self.window.settings_tabs.setCurrentIndex(0)
        menu = QMenu(self.window.settings_dialog)
        menu.addAction("Example action")
        backgrounds = []
        for theme in ("light", "dark"):
            self.window.theme_combo.setCurrentIndex(self.window.theme_combo.findData(theme))
            toggle.setChecked(False)
            self.app.processEvents()
            unchecked = toggle.grab().toImage()
            toggle.setChecked(True)
            self.app.processEvents()
            checked = toggle.grab().toImage()
            self.assertNotEqual(unchecked, checked)
            menu.ensurePolished()
            self.assertIn("QMenu", self.window.styleSheet())
            background = menu.palette().color(QPalette.ColorRole.Window)
            foreground = menu.palette().color(QPalette.ColorRole.WindowText)
            self.assertGreater(abs(background.lightness() - foreground.lightness()), 60)
            backgrounds.append(background)
        self.assertNotEqual(backgrounds[0], backgrounds[1])
        menu.deleteLater()

    def test_media_controls_are_round_and_disabled_for_empty_queue(self):
        self.window.show()
        controls = self.window.centralWidget().findChildren(QPushButton, "mediaControl")
        play = self.window.centralWidget().findChild(QPushButton, "play")
        self.assertEqual(len(controls), 3)
        self.assertIsNotNone(play)
        for theme in ("light", "dark"):
            self.window.theme_combo.setCurrentIndex(self.window.theme_combo.findData(theme))
            self.app.processEvents()
            for button in controls + [play]:
                self.assertFalse(button.isEnabled())
                self.assertEqual(button.width(), button.height())
                self.assertTrue(button.accessibleName())
                frame = button.parentWidget()
                image = frame.grab().toImage()
                ratio = image.devicePixelRatio()
                point = button.mapTo(frame, button.rect().topLeft())
                def pixel(x, y):
                    return image.pixelColor(round(x * ratio), round(y * ratio))
                background = pixel(point.x() - 2, point.y() + 2)
                self.assertEqual(pixel(point.x() + 2, point.y() + 2), background)
                self.assertNotEqual(pixel(point.x() + button.width() // 2, point.y() + 2), background)

    def test_playback_view_modes_and_return(self):
        self.window.show()
        self.window.navigation.setCurrentRow(2)
        for theme in ("light", "dark"):
            self.window.theme_combo.setCurrentIndex(self.window.theme_combo.findData(theme))
            self.window.findChild(QToolButton, "openMiniPlayer").click()
            self.app.processEvents()
            mini = self.window.mini_player
            full = self.window.full_screen_player
            self.assertTrue(mini.isVisible())
            self.assertTrue(self.window.isVisible())
            self.assertFalse(full.isVisible())
            self.assertLess(mini.width(), self.window.width())
            for view in (mini, full):
                controls = view.findChildren(QPushButton)
                self.assertEqual(len(controls), 4)
                self.assertTrue(all(not button.isEnabled() for button in controls))
            mini.findChild(QToolButton, "miniFullScreen").click()
            QTest.qWait(500)
            self.assertFalse(mini.isVisible())
            self.assertTrue(full.isVisible())
            self.assertTrue(full.isFullScreen(), f"state={full.windowState()}, geometry={full.geometry()}, screen={full.screen().geometry()}")
            art = full.findChild(AlbumArt, "albumArt")
            self.assertEqual((art.width(), art.height()), (264, 264))
            self.assertFalse(art.grab().isNull())
            self.assertTrue(full.findChild(QWidget, "spectrumPreview").isVisible())
            self.assertTrue(full.findChild(QScrollArea, "fullScreenStageScroll").widgetResizable())
            QTest.keyClick(full, Qt.Key.Key_Escape)
            self.app.processEvents()
            self.assertFalse(full.isVisible())
            self.assertTrue(self.window.isVisible())
            self.assertEqual(self.window.pages.currentIndex(), 2)
            self.window.findChild(QToolButton, "openFullScreen").click()
            QTest.qWait(500)
            self.assertTrue(full.isFullScreen())
            full.findChild(QToolButton, "fullScreenMiniPlayer").click()
            self.app.processEvents()
            self.assertFalse(full.isVisible())
            self.assertTrue(mini.isVisible())
            mini.findChild(QToolButton, "closeMiniPlayer").click()
            self.app.processEvents()
            self.assertFalse(mini.isVisible())
        self.window.open_full_screen()
        self.window.close()
        self.app.processEvents()
        self.assertFalse(self.window.full_screen_player.isVisible())

    def test_rc1_banner_settings_and_about_versions_match(self):
        self.assertEqual(PREVIEW_VERSION, "0.0.6.0-rc1")
        self.assertEqual(self.window.windowTitle(), f"7ZLAF Studio {PREVIEW_VERSION}")
        banner = self.window.findChild(QLabel, "notice")
        self.assertTrue(banner.text().startswith(PREVIEW_VERSION + " RC1"))
        self.assertIn("Release candidate", self.window.findChild(QLabel, "previewNote").text())
        self.assertEqual(self.window.runtime_info.text().splitlines()[0], PREVIEW_VERSION)
        self.window.open_about()
        about = self.window.settings_dialog.findChild(QWidget, "aboutDialog")
        about_version = about.findChild(QLabel, "aboutVersion").text()
        about_changes = about.findChild(QLabel, "aboutChanges").text()
        self.assertIn("Release candidate (Qt interface)", about_version)
        self.assertNotIn("Experimental Qt preview", about_version)
        self.assertIn(PREVIEW_VERSION, about_version)
        self.assertIn(PREVIEW_VERSION, about.findChild(QLabel, "aboutNotice").text())
        self.assertIn("Qt-only release candidate over Tk-free backends", about.findChild(QLabel, "aboutNotice").text())
        self.assertIn("0.0.6.0-rc1:", about_changes)
        self.assertIn("Qt-only release candidate", about_changes)
        self.assertIn("Tk-free Windows/Linux backends", about_changes)
        self.assertNotIn("classic player distinct", about_changes)
        for historical in ("Beta 7:", "Beta 6:", "Beta 5:", "Beta 4:", "Beta 3:", "Beta 2:"):
            self.assertIn(historical, about_changes)
        self.assertNotIn("Wayland alpha", self.window.runtime_info.text())
        self.assertIn("CD ripping", self.window.findChild(QLabel, "encoderBackendLabel").text())
        with patch.object(self.window, "show_message", return_value=QMessageBox.StandardButton.No) as prompt:
            self.window.reset_all_settings()
        prompt.assert_called_once()
        self.assertEqual(prompt.call_args.args[2], "Reset all settings?")
        self.assertNotIn("Classic player settings", prompt.call_args.args[3])
        self.assertNotIn("only affects the Qt preview", prompt.call_args.args[3])

    def test_cd_artwork_is_not_reloaded_on_each_playback_poll(self):
        self.window.refresh_player_cd_panel()
        with patch.object(self.window.player_cd_art, "setPixmap") as set_pixmap:
            for _ in range(5):
                self.window.disc_page.update_buttons()
            set_pixmap.assert_not_called()
            self.window.disc_page.disc_artwork = b"new-invalid-art"
            self.window.disc_page.update_buttons()
            set_pixmap.assert_called_once()
            self.window.disc_page.clear_disc()
            self.assertEqual(self.window._player_cd_artwork, b"")

    def test_player_track_card_artwork_stays_top_aligned_and_compact(self):
        self.window.show()
        for width, height in ((1200, 800), (1600, 900), (2560, 1440)):
            self.window.resize(width, height)
            self.app.processEvents()
            stage = self.window.findChild(QWidget, "stage")
            art = stage.findChild(AlbumArt)
            title = stage.findChild(QLabel, "currentTrack")
            title_top = title.mapTo(stage, title.rect().topLeft()).y()
            self.assertLessEqual(abs(art.y() - title_top), 4)
            self.assertLess(stage.height(), art.height() + 70)
            self.assertFalse(art.geometry().intersects(title.rect().translated(title.mapTo(stage, title.rect().topLeft()))))

    def test_full_screen_transport_stays_visible_with_long_metadata(self):
        full = self.window.full_screen_player
        full.showNormal()
        long_title = "Long album title and performer " * 100
        for label in full.findChildren(QLabel, "currentTrack"):
            label.setText(long_title)
        for width, height in ((800, 480), (1280, 720), (1920, 1080)):
            full.resize(width, height)
            self.app.processEvents()
            self.assertLessEqual(full.width(), width)
            self.assertLessEqual(full.height(), height)
            frame = full.findChild(QWidget, "transport")
            self.assertTrue(full.rect().contains(frame.geometry()))
            for control in frame.findChildren(QWidget):
                if control.objectName() in ("play", "mediaControl", "shuffleMode", "loopMode"):
                    position = control.mapTo(frame, control.rect().topLeft())
                    self.assertTrue(frame.rect().contains(control.rect().translated(position)))
                    self.assertTrue(control.isVisible())
            label = frame.findChild(QLabel, "currentTrack")
            self.assertFalse(label.wordWrap())
            self.assertLessEqual(label.height(), label.fontMetrics().height() + 4)

    def test_cd_actions_use_multiple_rows_and_cancel_reflects_work(self):
        self.window.show()
        self.window.select_page(2)
        self.app.processEvents()
        page = self.window.disc_page
        positions = {button.y() for button in page.buttons}
        self.assertEqual(len(positions), 2)
        self.assertFalse(page.cancel_button.isEnabled())
        self.window.media.jobs["Task"] = object()
        try:
            page.update_buttons()
            self.assertTrue(page.cancel_button.isEnabled())
            self.assertTrue(all(not button.isEnabled() for button in page.buttons))
        finally:
            del self.window.media.jobs["Task"]
            page.update_buttons()
        self.assertFalse(page.cancel_button.isEnabled())

    def test_player_components_and_responsive_layout(self):
        self.assertIsNotNone(self.window.findChild(QScrollArea, "playerScroll"))
        self.assertIsNotNone(self.window.findChild(QWidget, "albumArt"))
        self.assertIsNotNone(self.window.findChild(QWidget, "spectrumPreview"))
        self.assertIsNotNone(self.window.findChild(QWidget, "playerInspector"))
        self.window.resize(800, 800)
        self.window.update_player_layout()
        self.assertEqual(self.window.player_columns.direction(), QBoxLayout.Direction.TopToBottom)
        self.window.resize(1300, 800)
        self.window.update_player_layout()
        self.assertEqual(self.window.player_columns.direction(), QBoxLayout.Direction.LeftToRight)

    def test_all_pages_remain_reachable_at_compact_and_large_sizes(self):
        self.window.show()
        for width, height in ((640, 480), (800, 600), (1200, 800)):
            self.window.resize(width, height)
            self.app.processEvents()
            self.assertLessEqual(self.window.width(), width)
            self.assertLessEqual(self.window.height(), height)
            self.assertGreater(self.window.width(), 0)
            self.assertGreater(self.window.height(), 0)
            for index in range(self.window.pages.count()):
                self.window.select_page(index)
                self.app.processEvents()
                scroll = self.window.pages.widget(index)
                self.assertIsInstance(scroll, QScrollArea)
                self.assertTrue(scroll.widgetResizable())
                self.assertTrue(scroll.isVisible())
                self.assertGreater(scroll.viewport().width(), 0)
                self.assertGreater(scroll.viewport().height(), 0)
                content = scroll.widget()
                controls = (child for child in content.findChildren(QWidget) if isinstance(child, (QPushButton, QLineEdit, QCheckBox)))
                for control in controls:
                    scroll.ensureWidgetVisible(control)
                    self.app.processEvents()
                    self.assertTrue(scroll.viewport().rect().intersects(
                        control.rect().translated(control.mapTo(scroll.viewport(), control.rect().topLeft()))),
                        f"{index}: {control.objectName()} at {width}x{height}")
            self.window.window_scroll.ensureWidgetVisible(self.window.navigation)
            self.assertTrue(self.window.navigation.isVisible())

    def test_default_album_art_displays_supplied_logo(self):
        self.window.show()
        self.app.processEvents()
        art = self.window.findChild(AlbumArt, "albumArt")
        self.assertIsNotNone(art)
        self.assertEqual((art.artwork.width(), art.artwork.height()), (2048, 2048))
        image = art.grab().toImage()
        ratio = image.devicePixelRatio()
        expected = QImage(image.size(), QImage.Format.Format_ARGB32_Premultiplied)
        expected.setDevicePixelRatio(ratio)
        painter = QPainter(expected)
        painter.setRenderHint(QPainter.RenderHint.SmoothPixmapTransform)
        painter.drawPixmap(QRectF(2, 2, art.width() - 4, art.height() - 4), art.artwork, QRectF(art.artwork.rect()))
        painter.end()
        for x, y in ((25, 30), (70, 70), (100, 110)):
            actual_pixel = image.pixelColor(round((x + 2) * ratio), round((y + 2) * ratio))
            expected_pixel = expected.pixelColor(round((x + 2) * ratio), round((y + 2) * ratio))
            self.assertEqual(actual_pixel, expected_pixel)
        with patch("qt_preview.QPixmap") as pixmap:
            pixmap.return_value.isNull.return_value = True
            with self.assertRaisesRegex(RuntimeError, "Default album artwork could not be loaded"):
                AlbumArt()

    def test_glass_background_on_all_pages(self):
        self.window.show()
        for width in (800, 1300):
            self.window.resize(width, 800)
            for index in range(5):
                self.window.select_page(index)
                self.app.processEvents()
                page = self.window.pages.widget(index)
                background = page.widget() if isinstance(page, QScrollArea) else page
                self.assertIsInstance(background, GlassBackground)
                image = background.grab().toImage()
                self.assertFalse(image.isNull())
                top = image.pixelColor(2, 2)
                bottom = image.pixelColor(image.width() - 3, image.height() - 3)
                self.assertNotEqual(top, bottom, f"flat background on page {index} at width {width}")
                self.assertEqual(top.alpha(), 255)
                self.assertEqual(bottom.alpha(), 255)

    def test_transparency_settings_persist_and_restore(self):
        with patch.object(QApplication, "platformName", return_value="windows"):
            window = PreviewWindow(self.settings)
            self.assertFalse(window.glass_checkbox.isChecked())
            self.assertEqual(window.opacity_slider.value(), 94)
            window.glass_checkbox.setChecked(True)
            self.assertAlmostEqual(window.windowOpacity(), 0.94, delta=0.01)
            window.opacity_slider.setValue(75)
            self.assertAlmostEqual(window.windowOpacity(), 0.75, delta=0.01)
            window.close()
            restored = PreviewWindow(self.settings)
            self.assertTrue(restored.glass_checkbox.isChecked())
            self.assertEqual(restored.opacity_slider.value(), 75)
            self.assertAlmostEqual(restored.windowOpacity(), 0.75, delta=0.01)
            restored.glass_checkbox.setChecked(False)
            self.assertEqual(restored.windowOpacity(), 1.0)
            self.assertFalse(restored.opacity_slider.isEnabled())
            restored.close()
            reopened = PreviewWindow(self.settings)
            self.assertFalse(reopened.glass_checkbox.isChecked())
            self.assertEqual(reopened.opacity_slider.value(), 75)
            self.assertEqual(reopened.windowOpacity(), 1.0)
            reopened.close()

    def test_windows_opacity_applies_to_new_and_existing_dialogs(self):
        with patch.object(QApplication, "platformName", return_value="windows"):
            window = PreviewWindow(self.settings)
            self.addCleanup(window.close)
            window.glass_checkbox.setChecked(True)
            window.opacity_slider.setValue(60)
            window.open_settings()
            window.open_about()
            from PySide6.QtWidgets import QDialog
            about = window.settings_dialog.findChild(QDialog, "aboutDialog")
            window.open_changelog(about)
            changelog = about.findChild(QDialog, "changelogDialog")
            for dialog in (window.settings_dialog, window.mini_player, window.full_screen_player, about, changelog):
                self.assertAlmostEqual(dialog.windowOpacity(), 0.6, delta=0.01)
            window.glass_checkbox.setChecked(False)
            for dialog in (window.settings_dialog, window.mini_player, window.full_screen_player, about, changelog):
                self.assertEqual(dialog.windowOpacity(), 1.0)
            changelog.close()
            about.close()

    def test_wayland_transparency_persists_and_renders_alpha(self):
        self.settings.setValue("glass/enabled", True)
        self.settings.setValue("glass/opacity", 75)
        with patch.object(QApplication, "platformName", return_value="wayland"):
            window = PreviewWindow(self.settings)
            window.show()
            self.app.processEvents()
            self.assertTrue(window.testAttribute(Qt.WidgetAttribute.WA_TranslucentBackground))
            self.assertTrue(window.glass_checkbox.isEnabled())
            self.assertTrue(window.opacity_slider.isEnabled())
            self.assertTrue(window.content_opacity.isEnabled())
            self.assertAlmostEqual(window.content_opacity.opacity(), 0.75)
            image = window.grab().toImage()
            self.assertLess(image.pixelColor(20, 20).alpha(), 255)
            window.opacity_slider.setValue(60)
            self.app.processEvents()
            self.assertLess(window.grab().toImage().pixelColor(20, 20).alpha(), image.pixelColor(20, 20).alpha())
            window.tab_buttons[1].click()
            self.assertEqual(window.pages.currentIndex(), 1)
            window.open_settings()
            self.assertTrue(window.settings_dialog.isVisible())
            window.glass_checkbox.setChecked(False)
            self.assertFalse(window.content_opacity.isEnabled())
            window.close()
            restored = PreviewWindow(self.settings)
            self.assertFalse(restored.glass_checkbox.isChecked())
            self.assertEqual(restored.opacity_slider.value(), 60)
            restored.glass_checkbox.setChecked(True)
            self.assertAlmostEqual(restored.content_opacity.opacity(), 0.60)
            restored.close()

    def test_appearance_applies_to_existing_and_new_dialogs_and_popups(self):
        with patch.object(QApplication, "platformName", return_value="wayland"):
            window = PreviewWindow(self.settings)
            self.addCleanup(window.close)
            window.show()
            window.glass_checkbox.setChecked(True)
            window.opacity_slider.setValue(60)
            window.theme_combo.setCurrentIndex(window.theme_combo.findData("dark"))
            window.open_settings()
            window.open_about()
            from PySide6.QtWidgets import QDialog
            about = window.settings_dialog.findChild(QDialog, "aboutDialog")
            window.open_changelog(about)
            changelog = about.findChild(QDialog, "changelogDialog")
            window.open_mini_player()
            self.app.processEvents()
            for dialog in (window.settings_dialog, window.mini_player, window.full_screen_player, about, changelog):
                self.assertTrue(dialog.testAttribute(Qt.WidgetAttribute.WA_TranslucentBackground))
                self.assertTrue(dialog.opacity_effect.isEnabled())
                self.assertAlmostEqual(dialog.opacity_effect.opacity(), 0.6)
            for dialog in (window.settings_dialog, window.mini_player, about, changelog):
                self.assertAlmostEqual(dialog.grab().toImage().pixelColor(5, 5).alpha(), 153, delta=2)
            observed = []
            def check_message():
                message = QApplication.activeModalWidget()
                observed.append((message.opacity_effect.opacity(), message.defaultButton().text(), message.styleSheet()))
                message.done(QMessageBox.StandardButton.No)
            QTimer.singleShot(100, check_message)
            result = window.show_message(window.settings_dialog, QMessageBox.Icon.Question, "Confirm", "Example", QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No, QMessageBox.StandardButton.No)
            self.assertEqual(result, QMessageBox.StandardButton.No)
            self.assertEqual(len(observed), 1)
            self.assertAlmostEqual(observed[0][0], 0.6)
            self.assertIn("No", observed[0][1])
            window.glass_checkbox.setChecked(False)
            for dialog in (window.settings_dialog, window.mini_player, window.full_screen_player, about, changelog):
                self.assertFalse(dialog.opacity_effect.isEnabled())
            for dialog in (window.settings_dialog, window.mini_player, about, changelog):
                self.assertEqual(dialog.grab().toImage().pixelColor(5, 5).alpha(), 255)
            changelog.close()
            about.close()

    def test_wayland_window_edges_follow_content_opacity(self):
        with patch.object(QApplication, "platformName", return_value="wayland"):
            window = PreviewWindow(self.settings)
            self.addCleanup(window.close)
            window.show()
            for theme in ("light", "dark"):
                window.theme_combo.setCurrentIndex(window.theme_combo.findData(theme))
                for enabled, opacity in ((False, 94), (True, 94), (True, 60), (True, 100), (False, 60)):
                    with self.subTest(theme=theme, enabled=enabled, opacity=opacity):
                        window.opacity_slider.setValue(opacity)
                        window.glass_checkbox.setChecked(enabled)
                        self.app.processEvents()
                        image = window.grab().toImage()
                        expected = round(255 * opacity / 100) if enabled else 255
                        for x, y in ((1, 1), (image.width() - 2, 1), (1, image.height() - 2),
                                     (image.width() - 2, image.height() - 2), (image.width() // 2, 1),
                                     (1, image.height() // 2)):
                            self.assertAlmostEqual(image.pixelColor(x, y).alpha(), expected, delta=1,
                                                   msg=f"Transparent gap at window edge ({x}, {y})")

    def test_wayland_backends_enable_checkbox_independently_of_distro(self):
        for backend in ("wayland", "wayland-egl"):
            for distro in ("Bazzite", "Fedora Linux", "Ubuntu", "Debian GNU/Linux", "Arch Linux", "openSUSE Tumbleweed"):
                with self.subTest(backend=backend, distro=distro), \
                     patch.object(QApplication, "platformName", return_value=backend), \
                     patch("qt_preview.QSysInfo.prettyProductName", return_value=distro):
                    window = PreviewWindow(self.settings)
                    self.assertTrue(window.glass_checkbox.isEnabled())
                    self.assertIn(distro, window.runtime_info.text())
                    self.assertIn(f"Display backend: {backend}", window.runtime_info.text())
                    self.assertIn(PREVIEW_VERSION, window.runtime_info.text())
                    window.glass_checkbox.click()
                    self.assertTrue(window.opacity_slider.isEnabled())
                    self.assertTrue(window.content_opacity.isEnabled())
                    self.assertNotIn("unavailable", window.glass_status.text())
                    window.glass_checkbox.click()
                    self.assertFalse(window.content_opacity.isEnabled())
                    window.close()

    def test_native_wayland_surface_has_alpha(self):
        if not self.app.platformName().lower().startswith("wayland"):
            self.skipTest("Requires a real Wayland compositor; platform mocks do not validate surfaces")
        self.window.show()
        self.assertTrue(QTest.qWaitForWindowExposed(self.window))
        self.assertGreaterEqual(self.window.windowHandle().format().alphaBufferSize(), 8)
        self.assertTrue(self.window.glass_checkbox.isEnabled())
        self.window.glass_checkbox.click()
        self.window.opacity_slider.setValue(60)
        QTest.qWait(100)
        self.assertAlmostEqual(self.window.content_opacity.opacity(), 0.6)
        self.window.glass_checkbox.click()
        self.assertFalse(self.window.content_opacity.isEnabled())
        self.assertGreaterEqual(self.window.windowHandle().format().alphaBufferSize(), 8)

    def test_unsupported_platform_remains_opaque_without_losing_preference(self):
        self.settings.setValue("glass/enabled", True)
        self.settings.setValue("glass/opacity", 75)
        with patch.object(QApplication, "platformName", return_value="minimal"):
            window = PreviewWindow(self.settings)
            self.assertTrue(window.glass_checkbox.isChecked())
            self.assertFalse(window.glass_checkbox.isEnabled())
            self.assertFalse(window.opacity_slider.isEnabled())
            self.assertEqual(window.windowOpacity(), 1.0)
            self.assertIn("unavailable", window.glass_status.text())
            self.assertIn("'minimal'", window.glass_status.text())
            self.assertIn("Display backend: minimal", window.runtime_info.text())
            window.close()
        with patch.object(QApplication, "platformName", return_value="windows"):
            window = PreviewWindow(self.settings)
            self.assertTrue(window.glass_checkbox.isChecked())
            self.assertAlmostEqual(window.windowOpacity(), 0.75, delta=0.01)
            window.close()

    def test_mini_player_preserves_portrait_ratio_artwork_and_control_order(self):
        self.window.open_mini_player()
        mini = self.window.mini_player
        art = mini.findChild(AlbumArt)
        transport = mini.findChild(QWidget, "transport")
        for width, height in ((320, 640), (240, 480), (360, 720), (280, 620)):
            mini.resize(width, height)
            self.app.processEvents()
            self.assertEqual(mini.height(), mini.width() * 2)
            self.assertEqual(art.width(), art.height())
            self.assertGreaterEqual(art.width(), 200)
            self.assertLess(art.geometry().bottom(), transport.geometry().top())
            self.assertTrue(mini.rect().contains(transport.geometry()))
            self.assertTrue(mini.rect().contains(art.geometry()))
        mini.findChild(QToolButton, "miniFullScreen").click()
        self.app.processEvents()
        self.assertFalse(mini.isVisible())
        self.assertTrue(self.window.full_screen_player.isFullScreen())

    def test_settings_dialog_and_light_shafts(self):
        self.window.show()
        self.window.open_settings()
        self.app.processEvents()
        self.assertTrue(self.window.settings_dialog.isVisible())
        self.assertTrue(self.window.settings_dialog.isWindow())
        scroll = self.window.settings_tabs.widget(0)
        self.assertIsInstance(scroll, QScrollArea)
        self.window.settings_dialog.resize(420, 300)
        self.app.processEvents()
        self.assertGreater(scroll.verticalScrollBar().maximum(), 0)
        scroll.ensureWidgetVisible(self.window.edge_slider)
        self.assertGreater(scroll.verticalScrollBar().value(), 0)
        background = self.window.pages.widget(0).widget()
        self.assertEqual(background.shaft_strength, 55)
        self.window.shaft_checkbox.setChecked(False)
        self.assertEqual(background.shaft_strength, 0)
        self.assertFalse(self.window.shaft_slider.isEnabled())
        without = background.grab().toImage()
        self.window.shaft_slider.setValue(100)
        self.window.shaft_checkbox.setChecked(True)
        self.app.processEvents()
        with_shafts = background.grab().toImage()
        self.assertEqual(background.shaft_strength, 100)
        self.assertNotEqual(without, with_shafts)
        self.window.settings_dialog.close()
        self.window.open_settings()
        self.assertTrue(self.window.settings_dialog.isVisible())
        restored = PreviewWindow(self.settings)
        self.assertTrue(restored.shaft_checkbox.isChecked())
        self.assertEqual(restored.shaft_slider.value(), 100)
        for page_background in restored.findChildren(GlassBackground):
            self.assertEqual(page_background.shaft_strength, 100)
        restored.shaft_checkbox.setChecked(False)
        restored.close()
        reopened = PreviewWindow(self.settings)
        self.assertFalse(reopened.shaft_checkbox.isChecked())
        self.assertEqual(reopened.shaft_slider.value(), 100)
        reopened.close()
        restored.close()

    def test_about_dialog_shows_version_and_change_log(self):
        self.window.open_settings()
        self.window.settings_dialog.findChild(QPushButton, "openAbout").click()
        self.app.processEvents()
        from PySide6.QtWidgets import QDialog, QLabel
        dialog = self.window.settings_dialog.findChild(QDialog, "aboutDialog")
        self.assertIsNotNone(dialog)
        self.assertTrue(dialog.isVisible())
        self.assertIn(PREVIEW_VERSION, dialog.findChild(QLabel, "aboutVersion").text())
        self.assertIn("Wayland", dialog.findChild(QLabel, "aboutChanges").text())
        self.assertIn(PREVIEW_VERSION, dialog.findChild(QLabel, "aboutNotice").text())
        self.assertEqual(dialog.findChild(QLabel, "aboutRuntime").text(), self.window.runtime_info.text())
        for theme in ("light", "dark"):
            self.window.theme_combo.setCurrentIndex(self.window.theme_combo.findData(theme))
            self.app.processEvents()
            image = dialog.grab().toImage()
            ratio = image.devicePixelRatio()
            background = image.pixelColor(2, 2)
            for name in ("aboutVersion", "aboutNotice", "aboutRuntime", "aboutChanges"):
                label = dialog.findChild(QLabel, name)
                point = label.mapTo(dialog, label.rect().topLeft())
                left, top = round(point.x() * ratio), round(point.y() * ratio)
                right = min(image.width(), round((point.x() + label.width()) * ratio))
                bottom = min(image.height(), round((point.y() + label.height()) * ratio))
                contrast = sum(
                    1 for y in range(max(0, top), bottom) for x in range(max(0, left), right)
                    if abs(image.pixelColor(x, y).lightness() - background.lightness()) > 60
                )
                self.assertGreater(contrast, 30, f"{name} text lacks contrast in {theme} mode")
        dialog.accept()
        self.assertFalse(dialog.isVisible())

    def test_about_hyperlink_opens_complete_master_changelog(self):
        from PySide6.QtWidgets import QDialog, QLabel, QTextBrowser
        self.window.open_about()
        self.app.processEvents()
        about = self.window.settings_dialog.findChild(QDialog, "aboutDialog")
        link = about.findChild(QLabel, "fullChangelogLink")
        self.assertIn('href="changelog"', link.text())
        self.assertIn("underline", link.text())
        self.assertFalse(link.openExternalLinks())
        link.setFocus()
        QTest.keyClick(link, Qt.Key.Key_Tab)
        QTest.keyClick(link, Qt.Key.Key_Return)
        self.app.processEvents()
        page = about.findChild(QDialog, "changelogDialog")
        self.assertIsNotNone(page)
        self.assertTrue(page.isVisible())
        browser = page.findChild(QTextBrowser, "fullChangelog")
        text = browser.toPlainText()
        self.assertIn("0.0.6.0-rc1", text)
        self.assertIn("Retires the legacy Tk/X11 classic player interface", text)
        self.assertNotIn("bundled classic player distinct", text)
        self.assertIn("0.0.6.0 beta 7", text)
        self.assertIn("beta 2 media hotfix 1 (0077a76)", text)
        self.assertIn("Master build source:", text)
        self.assertIn("v5.37", text)
        bundled = Path(__file__).with_name("full-changelog.html").read_text(encoding="utf-8")
        self.assertEqual(browser.document().toPlainText().count("Benchmark:"), bundled.count("<b>Benchmark:</b>"))
        self.assertGreater(bundled.count("<h3>"), 40)
        self.assertFalse(browser.openExternalLinks())
        for theme in ("light", "dark"):
            self.window.theme_combo.setCurrentIndex(self.window.theme_combo.findData(theme))
            self.app.processEvents()
            self.assertGreater(browser.verticalScrollBar().maximum(), 0)
            self.assertGreater(abs(browser.palette().text().color().lightness() - browser.palette().base().color().lightness()), 60)
            image = link.grab().toImage()
            expected = QColor("#8ed7ff" if theme == "dark" else "#0067a3")
            matching = sum(1 for y in range(image.height()) for x in range(image.width())
                           if image.pixelColor(x, y).rgb() == expected.rgb())
            self.assertGreater(matching, 20, f"Hyperlink color is not readable in {theme} mode")
        page.close()
        self.app.processEvents()
        self.assertTrue(about.isVisible())
        about.close()

    def test_missing_changelog_reports_error(self):
        from PySide6.QtWidgets import QDialog
        with patch("qt_preview.Path.read_text", side_effect=FileNotFoundError("full-changelog.html")), \
             patch.object(self.window, "show_message") as warning:
            self.window.open_changelog(self.window.settings_dialog)
        warning.assert_called_once()
        self.assertIn("could not be opened", warning.call_args.args[3])
        self.assertIsNone(self.window.settings_dialog.findChild(QDialog, "changelogDialog"))

    def test_player_artwork_background_and_light_shafts(self):
        player = self.window.pages.widget(0).widget()
        artwork = self.window.centralWidget().findChild(AlbumArt, "albumArt").artwork
        self.assertEqual(player.artwork.cacheKey(), artwork.cacheKey())
        full = self.window.full_screen_player.findChild(GlassBackground, "fullScreenBackground")
        self.assertEqual(full.artwork.toImage(), artwork.toImage())
        self.assertTrue(all(b.artwork.isNull() for b in self.window.findChildren(GlassBackground) if b not in (player, full)))
        for theme in ("light", "dark"):
            self.window.theme_combo.setCurrentIndex(self.window.theme_combo.findData(theme))
            self.window.blur_slider.setValue(20)
            self.window.shaft_slider.setValue(70)
            self.assertEqual((full.dark, full.blur_radius, full.shaft_strength), (theme == "dark", 20, 70))
            self.assertEqual(full.render_background(640, 400, 1), player.render_background(640, 400, 1))
        player.resize(640, 400)
        player.set_glass_effects(20, 0)
        player.set_shaft_strength(0)
        without_shafts = player.render_background(640, 400, 1)
        cached = player.grab().toImage()
        key = player._background_key
        player.set_shaft_strength(100)
        with_shafts = player.grab().toImage()
        self.assertEqual(key, player._background_key)
        self.assertNotEqual(cached, with_shafts)
        self.assertEqual(without_shafts, player.render_background(640, 400, 1))
        self.assertNotEqual(player.render_background(640, 400, 1), GlassBackground().render_background(640, 400, 1))

        background = GlassBackground()
        background.resize(200, 200)
        image = QImage(400, 200, QImage.Format.Format_ARGB32_Premultiplied)
        image.fill(QColor("red"))
        painter = QPainter(image)
        painter.fillRect(200, 0, 200, 200, QColor("blue"))
        painter.end()
        background.set_artwork(QPixmap.fromImage(image))
        sharp = background.grab().toImage()
        def color_at(image, x, y):
            ratio = image.devicePixelRatio()
            return image.pixelColor(round(x * ratio), round(y * ratio))
        self.assertGreater(color_at(sharp, 70, 100).red(), color_at(sharp, 70, 100).blue())
        self.assertGreater(color_at(sharp, 130, 100).blue(), color_at(sharp, 130, 100).red())
        background.set_glass_effects(30, 0)
        blurred = background.grab().toImage()
        self.assertLess(abs(color_at(blurred, 99, 100).red() - color_at(blurred, 101, 100).red()),
                        abs(color_at(sharp, 99, 100).red() - color_at(sharp, 101, 100).red()))
        replacement = QPixmap(32, 32)
        replacement.fill(QColor("green"))
        background.set_artwork(replacement)
        self.assertNotEqual(blurred, background.grab().toImage())
        background.set_artwork(QPixmap())
        self.assertTrue(background.artwork.isNull())
        self.assertNotEqual(blurred, background.grab().toImage())
        background.close()

    def test_glass_blur_and_refraction_rendering_and_persistence(self):
        background = GlassBackground()
        background.resize(640, 400)
        background.set_shaft_strength(100)
        background.set_glass_effects(0, 0)
        sharp = background.grab().toImage()
        background.set_glass_effects(30, 0)
        blurred = background.grab().toImage()
        self.assertNotEqual(blurred, sharp)
        def pixel(image, x, y):
            ratio = image.devicePixelRatio()
            return image.pixelColor(round(x * ratio), round(y * ratio))
        background.set_glass_effects(0, 100)
        refracted = background.grab().toImage()
        self.assertNotEqual(pixel(sharp, 2, 40), pixel(refracted, 2, 40))
        self.assertEqual(pixel(sharp, 300, 40), pixel(refracted, 300, 40))
        background.set_dark(True)
        self.assertNotEqual(pixel(refracted, 2, 40), pixel(background.grab().toImage(), 2, 40))
        background.close()

        self.window.blur_slider.setValue(20)
        self.window.edge_slider.setValue(85)
        self.assertTrue(all((b.blur_radius, b.edge_strength) == (20, 85) for b in self.window.findChildren(GlassBackground)))
        restored = PreviewWindow(self.settings)
        self.assertEqual((restored.blur_slider.value(), restored.edge_slider.value()), (20, 85))
        self.assertTrue(all((b.blur_radius, b.edge_strength) == (20, 85) for b in restored.findChildren(GlassBackground)))
        restored.close()

    def test_theme_selection_and_dialog_contrast(self):
        self.window.show()
        self.window.open_settings()
        for theme in ("light", "dark"):
            self.window.theme_combo.setCurrentIndex(self.window.theme_combo.findData(theme))
            self.app.processEvents()
            self.assertEqual(self.window.is_dark_theme(), theme == "dark")
            background = self.window.settings_dialog.grab().toImage().pixelColor(2, 2)
            foreground = self.window.opacity_label.palette().color(QPalette.ColorRole.WindowText)
            def luminance(color):
                values = [color.redF(), color.greenF(), color.blueF()]
                values = [v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4 for v in values]
                return 0.2126 * values[0] + 0.7152 * values[1] + 0.0722 * values[2]
            levels = sorted((luminance(background), luminance(foreground)))
            self.assertGreaterEqual((levels[1] + 0.05) / (levels[0] + 0.05), 4.5)
            for page_background in self.window.findChildren(GlassBackground):
                self.assertEqual(page_background.dark, theme == "dark")
        restored = PreviewWindow(self.settings)
        self.assertEqual(restored.theme_combo.currentData(), "dark")
        self.assertTrue(restored.is_dark_theme())
        restored.close()

    def test_system_theme_change_and_mica_fallback(self):
        self.window.theme_combo.setCurrentIndex(self.window.theme_combo.findData("system"))
        hints = QApplication.styleHints()
        with patch.object(hints, "colorScheme", return_value=Qt.ColorScheme.Dark):
            self.window.update_theme(Qt.ColorScheme.Dark)
            self.assertTrue(self.window.is_dark_theme())
            self.assertTrue(all(b.dark for b in self.window.findChildren(GlassBackground)))
        with patch.object(hints, "colorScheme", return_value=Qt.ColorScheme.Light):
            self.window.update_theme(Qt.ColorScheme.Light)
            self.assertFalse(self.window.is_dark_theme())
        with patch("qt_preview.windows_backdrop_supported", return_value=False):
            unsupported = PreviewWindow(self.settings)
            self.assertFalse(unsupported.mica_checkbox.isEnabled())
            self.assertIn("requires Windows", unsupported.mica_status.text())
            unsupported.close()

    def test_mica_preference_and_errors(self):
        with patch("qt_preview.windows_backdrop_supported", return_value=True), patch("qt_preview.apply_native_window_style", return_value=None) as native:
            window = PreviewWindow(self.settings)
            window.show()
            self.app.processEvents()
            native.assert_called_with(window, window.is_dark_theme(), True)
            window.mica_checkbox.setChecked(False)
            native.assert_called_with(window, window.is_dark_theme(), False)
            window.close()
            restored = PreviewWindow(self.settings)
            self.assertFalse(restored.mica_checkbox.isChecked())
            with patch("qt_preview.apply_native_window_style", return_value="Windows Mica request failed"):
                restored.show()
                self.assertIn("failed", restored.mica_status.text())
            restored.close()

    def test_legacy_checkbox_inventory_matches_both_classic_players(self):
        root = Path(__file__).resolve().parent.parent
        expected = {key: default for category, key, label, default in LEGACY_TOGGLES
                    if not key.startswith("terminal_")}
        self.assertEqual(len(expected), 21)
        self.assertIn("exclusive_var", expected)
        self.assertIn("cd_use_c2_var", expected)
        self.assertIn("cd_ctdb_var", expected)
        self.assertIn("batch_override_tags_var", expected)
        for path in (root / "windows" / "src" / "7zlaf_player.py",
                     root / "linux" / "7ZLAF_Studio_Portable" / "7zlaf_player.py"):
            source = ast.parse(path.read_text(encoding="utf-8-sig"))
            for node in ast.walk(source):
                if isinstance(node, ast.ClassDef):
                    self.assertNotIn(
                        node.name,
                        {"SevenZLAFStudioApp", "OnlineLookupDialog", "SpectrumVisualizer", "VerboseTerminalDock", "AeroGPURenderer"},
                        str(path),
                    )
                if isinstance(node, ast.Attribute):
                    self.assertNotEqual(node.attr, "BooleanVar", str(path))
        terminals = {key: default for category, key, label, default in LEGACY_TOGGLES if key.startswith("terminal_")}
        self.assertEqual(terminals, {f"terminal_{key}_all": key == "changelog"
                                     for key in ("player", "cd", "batch", "encoder", "changelog")})

    def test_settings_categories_placeholders_and_persistence(self):
        self.window.open_settings()
        tabs = self.window.settings_tabs
        self.assertEqual([tabs.tabText(i) for i in range(tabs.count())],
                         ["Appearance", "Playback", "CD ripper", "Conversion", "Batch converter", "Metadata", "Diagnostics", "System info"])
        self.assertEqual(len(self.window.placeholder_toggles), len(LEGACY_TOGGLES))
        self.assertIn("Settings persist locally", self.window.settings_dialog.findChild(QLabel, "placeholderNotice").text())
        for category, key, label, default in LEGACY_TOGGLES:
            toggle = self.window.placeholder_toggles[key]
            index = next(i for i in range(tabs.count()) if tabs.tabText(i) == category)
            tabs.setCurrentIndex(index)
            self.app.processEvents()
            self.assertTrue(tabs.widget(index).isAncestorOf(toggle))
            self.assertTrue(toggle.isEnabled())
            self.assertNotIn("placeholder", toggle.text().lower())
            self.assertEqual(toggle.isChecked(), default)
            toggle.click()
            self.assertEqual(toggle.isChecked(), not default)
        restored_settings = QSettings(self.settings.fileName(), QSettings.Format.IniFormat)
        restored = PreviewWindow(restored_settings)
        self.addCleanup(restored.close)
        for category, key, label, default in LEGACY_TOGGLES:
            self.assertEqual(restored.placeholder_toggles[key].isChecked(), not default)
        self.assertFalse(self.window.glass_checkbox.isChecked())
        self.assertEqual(self.window.opacity_slider.value(), 94)

    def test_reset_settings_confirmation_defaults_and_persistence(self):
        self.window.theme_combo.setCurrentIndex(self.window.theme_combo.findData("dark"))
        self.window.mica_checkbox.setChecked(False)
        self.window.glass_checkbox.setChecked(True)
        self.window.opacity_slider.setValue(60)
        self.window.shaft_checkbox.setChecked(False)
        self.window.shaft_slider.setValue(99)
        self.window.blur_slider.setValue(25)
        self.window.edge_slider.setValue(10)
        for category, key, label, default in LEGACY_TOGGLES:
            self.window.placeholder_toggles[key].setChecked(not default)
        before = {key: self.settings.value(key) for key in self.settings.allKeys()}
        button = self.window.settings_dialog.findChild(QPushButton, "resetAllSettings")
        with patch.object(self.window, "show_message", return_value=QMessageBox.StandardButton.No) as confirm:
            button.click()
        self.assertEqual(confirm.call_args.args[-1], QMessageBox.StandardButton.No)
        self.assertEqual(before, {key: self.settings.value(key) for key in self.settings.allKeys()})
        self.assertEqual(self.window.theme_combo.currentData(), "dark")
        self.settings.setValue("unrelated/key", "keep")
        with patch.object(self.window, "show_message", return_value=QMessageBox.StandardButton.Yes):
            button.click()
        restored = PreviewWindow(QSettings(self.settings.fileName(), QSettings.Format.IniFormat))
        self.addCleanup(restored.close)
        for window in (self.window, restored):
            self.assertEqual(window.theme_combo.currentData(), "system")
            self.assertTrue(window.mica_checkbox.isChecked())
            self.assertFalse(window.glass_checkbox.isChecked())
            self.assertEqual(window.opacity_slider.value(), 94)
            self.assertTrue(window.shaft_checkbox.isChecked())
            self.assertEqual(window.shaft_slider.value(), 55)
            self.assertEqual(window.blur_slider.value(), 8)
            self.assertEqual(window.edge_slider.value(), 60)
            for category, key, label, default in LEGACY_TOGGLES:
                self.assertEqual(window.placeholder_toggles[key].isChecked(), default, key)
            for background in window.findChildren(GlassBackground):
                self.assertEqual((background.blur_radius, background.edge_strength, background.shaft_strength), (8, 60, 55))
        self.assertEqual(self.settings.value("unrelated/key"), "keep")
        self.assertFalse(self.window.opacity_slider.isEnabled())
        if self.window.content_opacity:
            self.assertFalse(self.window.content_opacity.isEnabled())

    def test_equalizer_changes_persist_and_reset(self):
        self.window.eq_sliders[2].setValue(7)
        self.window.placeholder_toggles["eq_on_var"].setChecked(False)
        self.assertFalse(self.window.media.eq_enabled)
        self.assertEqual(self.window.media.eq_gains[2], 7)
        restored = PreviewWindow(QSettings(self.settings.fileName(), QSettings.Format.IniFormat))
        self.addCleanup(restored.close)
        self.assertFalse(restored.media.eq_enabled)
        self.assertEqual(restored.eq_sliders[2].value(), 7)
        with patch.object(self.window, "show_message", return_value=QMessageBox.StandardButton.Yes):
            self.window.reset_all_settings()
        self.assertTrue(self.window.media.eq_enabled)
        self.assertEqual(self.window.media.eq_gains, [0.0] * 10)
        self.assertEqual(self.settings.value("audio/eq_band_2", type=int), 0)

    def test_settings_storage_errors_are_visible_across_categories(self):
        with patch.object(self.settings, "status", return_value=QSettings.Status.AccessError):
            self.window.placeholder_toggles["eq_on_var"].click()
            self.assertIn("could not be saved", self.window.settings_status.text())
            self.window.opacity_slider.setValue(80)
            self.assertIn("could not be saved", self.window.settings_status.text())
        self.window.save_placeholder_settings()
        self.assertEqual(self.window.settings_status.text(), "")

    def test_settings_tabs_wrap_without_overlap_and_support_keyboard(self):
        self.window.open_settings()
        tabs = self.window.settings_tabs
        for width in (480, 680, 900, 480):
            self.window.settings_dialog.resize(width, 700)
            QTest.qWait(30)
            self.assertEqual(self.window.settings_dialog.width(), width)
            self.assertGreaterEqual(tabs.columns, 2)
            if width == 900:
                self.assertEqual(tabs.columns, 4)
            buttons = tabs.buttons
            self.assertEqual(len(buttons), 8)
            for index, button in enumerate(buttons):
                self.assertTrue(button.isVisible())
                self.assertGreaterEqual(button.width(), button.sizeHint().width())
                cell = tabs.tab_grid.cellRect(index // tabs.columns, index % tabs.columns)
                self.assertLessEqual(abs(button.width() - cell.width()), 1)
                self.assertTrue(tabs.tab_strip.rect().contains(button.geometry()))
                for other in buttons[index + 1:]:
                    self.assertFalse(button.geometry().intersects(other.geometry()))
                button.click()
                self.assertEqual(tabs.currentIndex(), index)
                self.assertTrue(button.isChecked())
                self.assertEqual(sum(item.isChecked() for item in buttons), 1)
            tabs.setCurrentIndex(0)
            buttons[0].setFocus()
            QTest.keyClick(buttons[0], Qt.Key.Key_Tab, Qt.KeyboardModifier.ControlModifier)
            self.assertEqual(tabs.currentIndex(), 1)
            QTest.keyClick(buttons[1], Qt.Key.Key_Tab, Qt.KeyboardModifier.ControlModifier | Qt.KeyboardModifier.ShiftModifier)
            self.assertEqual(tabs.currentIndex(), 0)

    def test_category_themes_scrolling_and_footer_at_small_size(self):
        self.window.open_settings()
        self.window.settings_dialog.resize(480, 440)
        tabs = self.window.settings_tabs
        for theme in ("light", "dark"):
            self.window.theme_combo.setCurrentIndex(self.window.theme_combo.findData(theme))
            for index in range(tabs.count()):
                tabs.setCurrentIndex(index)
                self.app.processEvents()
                scroll = tabs.widget(index)
                self.assertTrue(scroll.widgetResizable())
                self.assertTrue(scroll.isVisible())
                for name in ("resetAllSettings", "openAbout"):
                    button = self.window.settings_dialog.findChild(QPushButton, name)
                    self.assertTrue(button.isVisible())
                    self.assertTrue(self.window.settings_dialog.rect().contains(button.geometry()))
                for toggle in scroll.findChildren(QCheckBox):
                    foreground = toggle.palette().color(QPalette.ColorRole.WindowText)
                    background = scroll.widget().palette().color(QPalette.ColorRole.Window)
                    self.assertGreater(abs(foreground.lightness() - background.lightness()), 60)
        tabs.setCurrentIndex(0)
        self.app.processEvents()
        self.assertGreater(tabs.widget(0).verticalScrollBar().maximum(), 0)

    def test_system_info_runs_on_demand_without_blocking_and_copies_plain_text(self):
        self.assertIsNone(self.window.system_info_worker)
        self.assertFalse(self.window.system_info_copy.isEnabled())
        release = threading.Event()
        responsive = []
        def collect(cancelled):
            while not release.wait(0.01):
                if cancelled():
                    return "Detection cancelled."
            return "Hardware source: example\nGPU: <Example GPU>\nDetection diagnostics: test"
        with patch("system_info.collect_system_info", side_effect=collect) as collector:
            self.window.system_info_refresh.click()
            worker = self.window.system_info_worker
            self.assertIsNotNone(worker)
            self.assertFalse(self.window.system_info_refresh.isEnabled())
            self.window.refresh_system_info()
            self.assertIs(self.window.system_info_worker, worker)
            QTimer.singleShot(0, lambda: responsive.append(True))
            QTest.qWait(50)
            self.assertTrue(responsive)
            release.set()
            deadline = time.monotonic() + 5
            while self.window.system_info_worker is not None and time.monotonic() < deadline:
                QTest.qWait(10)
            self.assertIsNone(self.window.system_info_worker)
            collector.assert_called_once()
        report = self.window.system_info_report.toPlainText()
        self.assertIn("GPU: <Example GPU>", report)
        self.assertIn("Display backend:", report)
        self.assertTrue(self.window.system_info_refresh.isEnabled())
        self.assertTrue(self.window.system_info_copy.isEnabled())
        self.assertFalse(self.window.system_info_report.openExternalLinks())
        with patch.object(QApplication, "clipboard") as clipboard:
            self.window.system_info_copy.click()
            clipboard.return_value.setText.assert_called_once_with(report)

    def test_closing_window_cancels_hardware_worker(self):
        def collect(cancelled):
            while not cancelled():
                time.sleep(0.01)
            return "Detection cancelled."
        with patch("system_info.collect_system_info", side_effect=collect):
            self.window.show()
            self.window.system_info_refresh.click()
            worker = self.window.system_info_worker
            QTest.qWait(30)
            self.window.close()
            self.assertFalse(worker.isRunning())
            self.assertFalse(self.window.isVisible())
            self.app.processEvents()
            self.assertIsNone(self.window.system_info_worker)

    def test_queue_file_folder_removal_and_clear(self):
        first = Path(self.directory.name) / "Track 2.wav"
        second = Path(self.directory.name) / "Track 10.flac"
        first.touch()
        second.touch()
        with patch("qt_preview.QFileDialog.getExistingDirectory", return_value=self.directory.name):
            self.window.findChild(QPushButton, "addAudioFolder").click()
        self.assertEqual(self.window.audio_queue.paths, (first, second))
        self.assertEqual(self.window.queue_list.count(), 2)
        self.assertEqual(self.window.queue_table.item(0, 1).text(), first.name)
        self.assertIn("2 queued tracks", self.window.queue_count.text())
        self.window.queue_table.selectRow(0)
        self.window.findChild(QPushButton, "removeQueueTracks").click()
        self.assertEqual(self.window.audio_queue.paths, (second,))
        with patch("qt_preview.QFileDialog.getOpenFileNames", return_value=([str(first)], "")):
            self.window.findChild(QPushButton, "addAudioFiles").click()
        self.assertEqual(self.window.audio_queue.paths, (second, first))
        self.window.findChild(QPushButton, "clearQueue").click()
        self.assertEqual(self.window.queue_table.rowCount(), 0)
        self.assertEqual(self.window.queue_list.count(), 0)

    def test_queue_add_reports_invalid_file(self):
        with patch("qt_preview.QFileDialog.getOpenFileNames", return_value=(["missing.wav"], "")), \
             patch.object(self.window, "show_message") as message:
            self.window.findChild(QPushButton, "addAudioFiles").click()
        message.assert_called_once()
        self.assertIn("Audio file not found", message.call_args.args[3])
        self.assertEqual(self.window.audio_queue.paths, ())

    def test_migrated_controls_and_unimplemented_artwork_editor(self):
        buttons = self.window.centralWidget().findChildren(QPushButton)
        self.assertTrue(buttons)
        enabled = {button.objectName() for button in buttons if button.isEnabled()}
        all_names = {button.objectName() for button in buttons}
        self.assertTrue({"addAudioFiles", "addAudioFolder", "openArtworkTags", "removeQueueTracks", "clearQueue",
                         "startSingleConversion", "startBatchConversion",
                         "refreshPlayerCdDrives"}.issubset(enabled))
        self.assertTrue({"loadCdToQueue", "playCdNow", "ejectPlayerCd"}.issubset(all_names))
        self.assertIsNone(self.window.disc_page.findChild(QPushButton, "playSelectedCdTracks"))
        self.assertIsNotNone(self.window.settings_dialog.findChild(QWidget, "cdPlaybackSettingsSection"))
        artwork = next(button for button in buttons if button.text() == "Artwork & tags")
        self.assertTrue(artwork.isEnabled())
        artwork.click()
        self.assertEqual(self.window.navigation.currentRow(), 5)
        self.assertTrue(self.window.batch_conversion.recursive.isEnabled())
        self.assertFalse(self.window.single_conversion.title_entry.isReadOnly())
        self.assertTrue(self.window.single_conversion.source.isReadOnly())

    def test_migrated_appearance_folder_queue_and_diagnostics_toggles(self):
        # 1. Appearance toggles: aero_theme_var, aero_art_bg_var, aero_fx_var
        bg = self.window.pages.widget(0).widget()
        self.assertTrue(bg.artwork_enabled)
        self.window.placeholder_toggles["aero_art_bg_var"].setChecked(False)
        self.assertFalse(bg.artwork_enabled)
        self.window.placeholder_toggles["aero_fx_var"].setChecked(False)
        self.assertEqual(bg.blur_radius, 0)
        self.assertEqual(bg.edge_strength, 0)
        self.assertEqual(bg.shaft_strength, 0)
        self.assertFalse(self.window.blur_slider.isEnabled())
        self.window.placeholder_toggles["aero_theme_var"].setChecked(False)
        self.assertIn("background: #dceefa", self.window.styleSheet() if not self.window.is_dark_theme() else "background: #dceefa")

        # 2. Folder queue (autoload_sibling_folder_var) on empty queue vs disabled
        first = Path(self.directory.name) / "01 Intro.wav"
        second = Path(self.directory.name) / "02 Main.flac"
        first.touch()
        second.touch()
        self.window.placeholder_toggles["autoload_sibling_folder_var"].setChecked(False)
        self.window.open_paths([str(first)])
        self.assertEqual(self.window.audio_queue.paths, (first,))
        self.window.clear_queue()
        self.window.placeholder_toggles["autoload_sibling_folder_var"].setChecked(True)
        self.window.open_paths([str(first)])
        self.assertEqual(self.window.audio_queue.paths, (first, second))

        # 3. Diagnostics live log + cross-tab pinned bar
        self.window.placeholder_toggles["terminal_player_all"].setChecked(True)
        self.window.report_media_status("Player diagnostic check")
        self.assertIn("Player diagnostic check", self.window.diagnostics_terminal.toPlainText())
        self.assertFalse(self.window.shared_diagnostics_bar.isHidden())
        self.assertIn("Player diagnostic check", self.window.shared_diagnostics_bar.text())
        self.window.settings_dialog.findChild(QPushButton, "clearDiagnosticsLog").click()
        self.assertTrue(self.window.shared_diagnostics_bar.isHidden())

    def test_encoder_backend_setting_persists_warns_on_invalid_and_resets(self):
        from PySide6.QtWidgets import QComboBox, QSizePolicy
        from low_end_encoder import (
            DEFAULT_ENCODER_BACKEND,
            ENCODER_BACKEND_CLASSIC,
            ENCODER_BACKEND_V6_EXPERIMENTAL,
            ENCODER_BACKEND_V6_HIGH,
            ENCODER_BACKEND_V6_POTATO,
            ENCODER_BACKEND_V6_STANDARD,
        )

        self.assertEqual(DEFAULT_ENCODER_BACKEND, ENCODER_BACKEND_V6_STANDARD)
        combo = self.window.settings_dialog.findChild(QComboBox, "encoderBackend")
        note = self.window.settings_dialog.findChild(QLabel, "encoderBackendNote")
        self.assertIsNotNone(combo)
        self.assertIsNotNone(note)
        self.assertEqual(combo.currentData(), DEFAULT_ENCODER_BACKEND)
        self.assertIn("target 8 thread(s)", note.text())
        self.assertIn("resolved budget", note.text())
        self.assertIn("V6 - Standard (8 Threads mode)", self.window.single_conversion.notice.text())

        # Existing saved classic setting must be preserved across upgrades/restarts
        saved_classic_ini = os.path.join(self.directory.name, "saved_classic.ini")
        saved_classic_settings = QSettings(saved_classic_ini, QSettings.Format.IniFormat)
        saved_classic_settings.setValue("conversion/encoder_backend", "classic")
        saved_classic_settings.sync()
        preserved_classic = PreviewWindow(QSettings(saved_classic_ini, QSettings.Format.IniFormat))
        self.addCleanup(preserved_classic.close)
        self.assertEqual(preserved_classic.encoder_backend_combo.currentData(), "classic")
        classic_note = preserved_classic.settings_dialog.findChild(QLabel, "encoderBackendNote")
        self.assertNotIn("default", classic_note.text().lower())
        self.assertIn("multi-process", classic_note.text())
        self.assertIn("Standard v5 (multi-core) classic encoder", preserved_classic.single_conversion.notice.text())

        # Legacy saved low_end migrates cleanly to v6_potato without false corruption warnings
        legacy_ini = os.path.join(self.directory.name, "legacy_low_end.ini")
        legacy_settings = QSettings(legacy_ini, QSettings.Format.IniFormat)
        legacy_settings.setValue("conversion/encoder_backend", "low_end")
        legacy_settings.sync()
        migrated = PreviewWindow(QSettings(legacy_ini, QSettings.Format.IniFormat))
        self.addCleanup(migrated.close)
        self.assertEqual(migrated.encoder_backend_combo.currentData(), ENCODER_BACKEND_V6_POTATO)
        self.assertNotIn("Unrecognized saved encoder backend", migrated.settings_status.text())

        # Select V6 Potato backend and verify QSettings persistence across restart
        combo.setCurrentIndex(combo.findData(ENCODER_BACKEND_V6_POTATO))
        self.assertEqual(self.settings.value("conversion/encoder_backend"), ENCODER_BACKEND_V6_POTATO)
        self.assertIn("single-worker", note.text())
        self.assertIn("V6 - Potato (1 Thread Mode)", self.window.single_conversion.notice.text())
        self.assertIn("V6 - Potato (1 Thread Mode)", self.window.batch_conversion.notice.text())

        restored = PreviewWindow(QSettings(self.settings.fileName(), QSettings.Format.IniFormat))
        self.addCleanup(restored.close)
        self.assertEqual(restored.encoder_backend_combo.currentData(), ENCODER_BACKEND_V6_POTATO)
        self.assertIn("V6 - Potato (1 Thread Mode)", restored.single_conversion.notice.text())

        # Reset all settings restores DEFAULT_ENCODER_BACKEND (v6_standard)
        with patch.object(self.window, "show_message", return_value=QMessageBox.StandardButton.Yes):
            self.window.reset_all_settings()
        self.assertEqual(self.window.encoder_backend_combo.currentData(), DEFAULT_ENCODER_BACKEND)
        self.assertEqual(self.settings.value("conversion/encoder_backend"), DEFAULT_ENCODER_BACKEND)
        self.assertIn("V6 - Standard (8 Threads mode)", self.window.single_conversion.notice.text())

        # Unrecognized persisted value surfaces explicit warning and defaults safely to DEFAULT_ENCODER_BACKEND
        corrupt_ini = os.path.join(self.directory.name, "corrupt_encoder.ini")
        corrupt_settings = QSettings(corrupt_ini, QSettings.Format.IniFormat)
        corrupt_settings.setValue("conversion/encoder_backend", "nonexistent_v99")
        corrupt_settings.sync()
        warned = PreviewWindow(QSettings(corrupt_ini, QSettings.Format.IniFormat))
        self.addCleanup(warned.close)
        self.assertEqual(warned.encoder_backend_combo.currentData(), DEFAULT_ENCODER_BACKEND)
        self.assertIn("Unrecognized saved encoder backend", warned.settings_status.text())

        # Verify compression profile controls are enabled ONLY for Standard v5 (multi-core) ("classic")
        single = self.window.single_conversion
        batch = self.window.batch_conversion
        disc = self.window.disc_page
        disc.output_format.setCurrentIndex(disc.output_format.findData("7zlaf"))

        # Switch to classic -> all 3 profile combos enable; set non-default profiles
        combo.setCurrentIndex(combo.findData(ENCODER_BACKEND_CLASSIC))
        self.assertEqual(combo.currentText(), "Standard v5 (multi-core)")
        self.assertTrue(single.profile.isEnabled())
        self.assertTrue(batch.profile.isEnabled())
        self.assertTrue(disc.profile.isEnabled())
        single.profile.setCurrentText("Insane")
        batch.profile.setCurrentText("Aggressive")
        disc.profile.setCurrentText("Insane")

        # Every V6 mode disables profile controls while preserving stored selections
        for v6_id in (
            ENCODER_BACKEND_V6_STANDARD,
            ENCODER_BACKEND_V6_POTATO,
            ENCODER_BACKEND_V6_HIGH,
            ENCODER_BACKEND_V6_EXPERIMENTAL,
        ):
            combo.setCurrentIndex(combo.findData(v6_id))
            self.assertFalse(single.profile.isEnabled(), v6_id)
            self.assertFalse(batch.profile.isEnabled(), v6_id)
            self.assertFalse(disc.profile.isEnabled(), v6_id)
            self.assertEqual(single.profile.currentText(), "Insane")
            self.assertEqual(batch.profile.currentText(), "Aggressive")
            self.assertEqual(disc.profile.currentText(), "Insane")
            self.assertEqual(self.settings.value("cd/compression_profile", type=str), "Insane")

        # Switching back to Standard v5 (multi-core) re-enables profile controls with saved values intact
        combo.setCurrentIndex(combo.findData(ENCODER_BACKEND_CLASSIC))
        self.assertTrue(single.profile.isEnabled())
        self.assertTrue(batch.profile.isEnabled())
        self.assertTrue(disc.profile.isEnabled())
        self.assertEqual(single.profile.currentText(), "Insane")
        self.assertEqual(batch.profile.currentText(), "Aggressive")
        self.assertEqual(disc.profile.currentText(), "Insane")

        # WAV output on CD Ripper disables CD profile even when classic is active
        disc.output_format.setCurrentIndex(disc.output_format.findData("wav"))
        self.assertFalse(disc.profile.isEnabled())
        disc.output_format.setCurrentIndex(disc.output_format.findData("7zlaf"))
        self.assertTrue(disc.profile.isEnabled())

        # Reset all settings returns backend to v6_standard and immediately disables profile controls
        with patch.object(self.window, "show_message", return_value=QMessageBox.StandardButton.Yes):
            self.window.reset_all_settings()
        disc.output_format.setCurrentIndex(disc.output_format.findData("7zlaf"))
        self.assertFalse(single.profile.isEnabled())
        self.assertFalse(batch.profile.isEnabled())
        self.assertFalse(disc.profile.isEnabled())

        # Issue #16: Full-screen SpectrumPreview maintains wide Expanding geometry instead of collapsing
        from qt_preview import SpectrumPreview
        fs_spec_list = self.window.full_screen_player.findChildren(SpectrumPreview)
        self.assertEqual(len(fs_spec_list), 1)
        fs_spec = fs_spec_list[0]
        self.assertEqual(fs_spec.sizePolicy().horizontalPolicy(), QSizePolicy.Policy.Expanding)
        self.assertGreaterEqual(fs_spec.sizeHint().width(), 600)
        self.assertGreaterEqual(fs_spec.minimumSizeHint().width(), 200)
        self.window.full_screen_player.resize(1280, 720)
        self.window.full_screen_player.show()
        self.app.processEvents()
        try:
            self.assertGreaterEqual(fs_spec.width(), 500)
        finally:
            self.window.full_screen_player.hide()

    def test_audio_device_monitor_startup_hotplug_yes_no_exclusive_and_close_retry(self):
        import threading
        import time

        # Exercise REAL AudioDeviceMonitor.start() inside PreviewWindow
        self.audio_monitor_patch.stop()
        try:
            dev_flag = "is_wasapi" if sys.platform == "win32" else "is_alsa_hw"
            dev_key_setting = "audio/wasapi_id" if sys.platform == "win32" else "audio/hw_id"
            initial_dev = {
                "hw_id": "dac-initial",
                "label": "Initial Studio DAC",
                "name": "Initial Studio DAC",
                "index": 1,
                dev_flag: True,
            }
            hotplug_shared_only = {
                "hw_id": "bt-headset",
                "label": "Bluetooth Headset (Shared Only)",
                "name": "Bluetooth Headset (Shared Only)",
                "index": 2,
                dev_flag: False,
            }
            hotplug_usb_dac = {
                "hw_id": "usb-dac-pro",
                "label": "USB Reference DAC",
                "name": "USB Reference DAC",
                "index": 3,
                dev_flag: True,
            }

            current_inventory = [initial_dev]
            enum_gate = None
            enum_entered = threading.Event()

            def fake_enum():
                enum_entered.set()
                if enum_gate is not None:
                    enum_gate.wait(timeout=5.0)
                return list(current_inventory)

            ini_path = os.path.join(self.directory.name, "audio_monitor_test.ini")
            mon_settings = QSettings(ini_path, QSettings.Format.IniFormat)
            mon_settings.setValue(dev_key_setting, "dac-initial")
            mon_settings.sync()

            prompts = []

            with patch("audio_devices.AudioDeviceMonitor._enumerate", side_effect=fake_enum):
                win = PreviewWindow(mon_settings)
                win.disc_page.monitor_timer.stop()
                self.assertIsNotNone(win.audio_device_monitor)
                self.assertEqual(win.audio_device_monitor.timer.interval(), 3000)
                self.assertTrue(win.audio_device_monitor.timer.isActive())

                def wait_monitor_idle():
                    deadline = time.monotonic() + 5.0
                    while win.audio_device_monitor is not None and win.audio_device_monitor._worker is not None and time.monotonic() < deadline:
                        self.app.processEvents()
                        time.sleep(0.005)
                    if win.audio_device_monitor is not None:
                        self.assertIsNone(win.audio_device_monitor._worker)

                # 1) Startup async scan populates combo, preserves saved key, emits ZERO prompts & ZERO extra configure_output calls
                with patch.object(win, "show_message", side_effect=lambda *a: prompts.append(a) or QMessageBox.StandardButton.No), \
                     patch.object(win.media, "configure_output", wraps=win.media.configure_output) as cfg_spy:
                    wait_monitor_idle()
                    self.app.processEvents()
                    self.assertEqual(prompts, [])
                    cfg_spy.assert_not_called()
                    self.assertEqual(win.linux_output.devices.currentData(), "dac-initial")
                    self.assertEqual(win.linux_output.devices.currentText(), "Initial Studio DAC")

                    # Inventory-only rescan (same devices) never calls configure_output or prompts
                    win.audio_device_monitor.scan()
                    wait_monitor_idle()
                    self.app.processEvents()
                    self.assertEqual(prompts, [])
                    cfg_spy.assert_not_called()

                # 2) Hot-plug with default No leaves selection, QSettings, and playback untouched
                current_inventory = [initial_dev, hotplug_usb_dac]
                seen_defaults = []

                def choose_no(_parent, _icon, title, text, buttons, default):
                    seen_defaults.append((title, text, buttons, default))
                    return QMessageBox.StandardButton.No

                with patch.object(win, "show_message", side_effect=choose_no), \
                     patch.object(win.media, "configure_output", wraps=win.media.configure_output) as cfg_no_spy:
                    win.audio_device_monitor.scan()
                    wait_monitor_idle()
                    self.app.processEvents()
                    self.assertEqual(len(seen_defaults), 1)
                    self.assertEqual(seen_defaults[0][3], QMessageBox.StandardButton.No)
                    cfg_no_spy.assert_not_called()
                    self.assertEqual(win.linux_output.devices.currentData(), "dac-initial")
                    self.assertEqual(mon_settings.value(dev_key_setting, type=str), "dac-initial")

                # 3) Unplug + reconnect USB DAC and choose Yes -> selects exact route via existing apply()
                current_inventory = [initial_dev]
                win.audio_device_monitor.scan()
                wait_monitor_idle()
                self.app.processEvents()

                current_inventory = [initial_dev, hotplug_usb_dac]
                with patch.object(win, "show_message", return_value=QMessageBox.StandardButton.Yes), \
                     patch.object(win.media, "configure_output", wraps=win.media.configure_output) as cfg_yes_spy:
                    win.audio_device_monitor.scan()
                    wait_monitor_idle()
                    self.app.processEvents()
                    cfg_yes_spy.assert_called_once_with(False, "usb-dac-pro")
                    self.assertEqual(win.linux_output.devices.currentData(), "usb-dac-pro")
                    self.assertEqual(mon_settings.value(dev_key_setting, type=str), "usb-dac-pro")

                # 4) Enable Exclusive mode, then hot-plug shared-only headset and choose Yes -> explicitly rejected, no silent mode change
                win.linux_output.exclusive.setChecked(True)
                self.assertTrue(win.media.exclusive)
                current_inventory = [initial_dev, hotplug_usb_dac, hotplug_shared_only]
                dialog_calls = []

                def yes_then_ok(_parent, icon, title, text, buttons, default):
                    dialog_calls.append((icon, title, text, default))
                    if buttons & QMessageBox.StandardButton.Yes:
                        return QMessageBox.StandardButton.Yes
                    return QMessageBox.StandardButton.Ok

                with patch.object(win, "show_message", side_effect=yes_then_ok), \
                     patch.object(win.media, "configure_output", wraps=win.media.configure_output) as cfg_excl_spy:
                    win.audio_device_monitor.scan()
                    wait_monitor_idle()
                    self.app.processEvents()
                    cfg_excl_spy.assert_not_called()
                    self.assertEqual(len(dialog_calls), 2)
                    self.assertEqual(dialog_calls[1][1], "Incompatible exclusive output")
                    self.assertTrue(win.linux_output.exclusive.isChecked())
                    self.assertTrue(win.media.exclusive)
                    self.assertEqual(win.linux_output.devices.currentData(), "usb-dac-pro")

                # 5) Close while worker is pending -> defers safely, then stopped signal retries close automatically
                win.show()
                self.app.processEvents()
                win._audio_monitor_close_wait_ms = 0
                enum_gate = threading.Event()
                enum_entered.clear()
                win.audio_device_monitor.scan()
                deadline = time.monotonic() + 3.0
                while not enum_entered.is_set() and time.monotonic() < deadline:
                    time.sleep(0.005)
                self.assertTrue(enum_entered.is_set())

                self.assertFalse(win.close())
                self.assertTrue(win.isVisible())
                enum_gate.set()
                deadline = time.monotonic() + 5.0
                while win.isVisible() and time.monotonic() < deadline:
                    self.app.processEvents()
                    time.sleep(0.005)
                self.assertFalse(win.isVisible())
                self.assertIsNone(win.audio_device_monitor)
                win.deleteLater()
                QCoreApplication.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        finally:
            self.audio_monitor_patch.start()


if __name__ == "__main__":
    unittest.main()
