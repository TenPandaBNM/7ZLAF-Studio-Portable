"""No audio devices or other applications are controlled by these tests.

Run on Windows: windows\\.windows-build-venv\\Scripts\\python.exe -m unittest
  discover -s "UI-Overhaul preview" -p test_windows_media.py -v
The native smoke test uses only its own HWND and real desktop SMTC/ITaskbarList3.
"""

import ctypes
from ctypes import wintypes
from datetime import timedelta
from pathlib import Path
import sys
import threading
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

from PySide6.QtCore import QObject, Signal, Qt, QEvent
from PySide6.QtGui import QKeyEvent
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication, QMainWindow

import windows_media_integration as integration


class FakeMedia(QObject):
    changed = Signal()
    loaded = Signal(object, object)
    status = Signal(str)

    def __init__(self):
        super().__init__()
        self.engine = SimpleNamespace(lock=threading.Lock(), playing=False, get_time=lambda: 4.5)
        self.path = Path("test.7ZLAF")
        self.meta = {"tags": {"title": "Test title", "artist": "Test artist", "album": "Test album"},
                     "duration": 120.0, "art_bytes": b""}
        self.queue = SimpleNamespace(paths=[self.path])
        self.playback_state = "paused"
        self.calls = []
        self.messages = []
        self.status.connect(self.messages.append)

    def record(self, command, value=None):
        self.calls.append((command, value, threading.get_ident()))
        self.changed.emit()

    def toggle_play(self):
        self.engine.playing = not self.engine.playing
        self.playback_state = "playing" if self.engine.playing else "paused"
        self.record("toggle")

    def stop(self):
        self.engine.playing = False
        self.playback_state = "stopped"
        self.record("stop")

    def skip(self, offset):
        self.record("skip", offset)

    def seek(self, milliseconds):
        self.record("seek", milliseconds)


class FakeSMTC:
    def __init__(self):
        self.display_updater = SimpleNamespace(
            clear_all=Mock(), update=Mock(), thumbnail=None, music_properties=SimpleNamespace())
        self.add_button_pressed = Mock(return_value=11)
        self.add_playback_position_change_requested = Mock(return_value=12)
        self.remove_button_pressed = Mock()
        self.remove_playback_position_change_requested = Mock()
        self.update_timeline_properties = Mock()


@unittest.skipUnless(sys.platform == "win32", "Windows desktop integration")
class WindowsMediaTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])
        if cls.app.platformName() != "windows":
            raise unittest.SkipTest("Native Windows Qt platform required")

    def setUp(self):
        self.window = QMainWindow()
        self.window.setWindowTitle("7ZLAF Windows media test (no audio)")
        self.media = FakeMedia()
        self.smtc = FakeSMTC()
        self.mock_taskbar = Mock()
        self.get_for_window = patch("winrt.windows.media.interop.get_for_window", return_value=self.smtc)
        self.taskbar_factory = patch.object(integration, "_Taskbar", return_value=self.mock_taskbar)
        self.get_for_window.start()
        self.taskbar_factory.start()
        self.addCleanup(self.get_for_window.stop)
        self.addCleanup(self.taskbar_factory.stop)
        self.window.show()
        self.bridge = integration.WindowsMediaIntegration(self.window, self.media)
        self.addCleanup(self.window.close)
        self.addCleanup(self.bridge.close)
        self.drain()

    def drain(self):
        QTest.qWait(20)
        self.app.processEvents()

    def test_smtc_callbacks_are_queued_idempotent_and_run_on_gui_thread(self):
        from winrt.windows.media import SystemMediaTransportControlsButton as Button
        def callback(button):
            worker = threading.Thread(target=self.bridge._button_pressed,
                                      args=(None, SimpleNamespace(button=button)))
            worker.start()
            worker.join()
        callback(Button.PLAY)
        self.assertEqual(self.media.calls, [])
        self.drain()
        callback(Button.PLAY)
        self.drain()
        self.assertEqual(len(self.media.calls), 1)
        callback(Button.PAUSE)
        self.drain()
        callback(Button.PAUSE)
        self.drain()
        self.assertEqual([call[0] for call in self.media.calls], ["toggle", "toggle"])
        self.assertTrue(all(call[2] == threading.get_ident() for call in self.media.calls))
        callback(Button.NEXT)
        callback(Button.PREVIOUS)
        callback(Button.STOP)
        self.drain()
        self.assertEqual([(call[0], call[1]) for call in self.media.calls[-3:]],
                         [("skip", 1), ("skip", -1), ("stop", None)])

    def test_stopped_and_paused_at_zero_remain_distinct(self):
        from winrt.windows.media import MediaPlaybackStatus
        self.media.engine.get_time = lambda: 0
        self.media.playback_state = "paused"
        self.bridge.refresh()
        self.assertEqual(self.smtc.playback_status, MediaPlaybackStatus.PAUSED)
        self.media.stop()
        self.assertEqual(self.smtc.playback_status, MediaPlaybackStatus.STOPPED)

    def test_thumbnail_failure_is_not_reported_as_connected(self):
        self.mock_taskbar.update.side_effect = RuntimeError("shell failure")
        self.media.messages.clear()
        self.bridge.handle_native_message(self.bridge.taskbar_message)
        self.drain()
        self.assertIsNone(self.bridge.taskbar)
        self.assertTrue(any("shell failure" in message for message in self.media.messages))
        self.assertFalse(any("thumbnail media controls connected" in message for message in self.media.messages))

    def test_seek_callback_is_queued_and_clamped(self):
        self.bridge._seek_requested(None, SimpleNamespace(requested_playback_position=timedelta(seconds=150)))
        self.assertEqual(self.media.calls, [])
        self.drain()
        self.assertEqual(self.media.calls[-1][:2], ("seek", 120000))
        self.bridge._seek_requested(None, SimpleNamespace(requested_playback_position=timedelta(seconds=-5)))
        self.drain()
        self.assertEqual(self.media.calls[-1][:2], ("seek", 0))

    def test_metadata_timeline_and_queue_clear(self):
        from winrt.windows.media import MediaPlaybackStatus
        updater = self.smtc.display_updater
        self.assertEqual(updater.music_properties.title, "Test title")
        self.assertEqual(updater.music_properties.artist, "Test artist")
        self.assertIsNotNone(updater.thumbnail)
        self.assertGreater(self.bridge._art_stream.size, 0)
        timeline = self.smtc.update_timeline_properties.call_args.args[0]
        self.assertEqual(timeline.position, timedelta(seconds=4.5))
        self.assertEqual(timeline.max_seek_time, timedelta(seconds=120))
        self.media.engine.playing = True
        self.bridge.refresh()
        self.assertEqual(self.smtc.playback_status, MediaPlaybackStatus.PLAYING)
        self.media.queue.paths.clear()
        self.media.path = None
        self.media.meta = {}
        before = updater.clear_all.call_count
        self.bridge.refresh()
        self.assertEqual(updater.clear_all.call_count, before + 1)
        self.assertFalse(self.smtc.is_enabled)
        self.assertIsNone(self.bridge._art_stream)
        self.assertEqual(self.smtc.playback_status, MediaPlaybackStatus.STOPPED)
        self.assertEqual(self.smtc.update_timeline_properties.call_args.args[0].position, timedelta(0))

    def test_thumbnail_commands_and_explorer_reattach_are_queued(self):
        before = self.mock_taskbar.close.call_count
        self.bridge.handle_native_message(self.bridge.taskbar_message)
        self.assertEqual(self.mock_taskbar.close.call_count, before)
        self.drain()
        self.assertIs(self.bridge.taskbar, self.mock_taskbar)
        for identifier in integration.BUTTON_IDS:
            self.assertEqual(self.bridge.handle_native_message(
                integration.WM_COMMAND, (integration.THBN_CLICKED << 16) | identifier), (True, 0))
        self.assertEqual(self.media.calls, [])
        self.drain()
        self.assertEqual([call[:2] for call in self.media.calls],
                         [("skip", -1), ("toggle", None), ("skip", 1)])
        self.bridge.handle_native_message(self.bridge.taskbar_message)
        self.drain()
        self.mock_taskbar.close.assert_called()
        self.assertEqual(self.bridge.handle_native_message(integration.WM_COMMAND, 123), (False, 0))

    def test_foreground_keys_only_forward_to_shell_and_qt_does_not_toggle(self):
        user = SimpleNamespace(DefWindowProcW=Mock(return_value=1))
        with patch.object(ctypes, "WinDLL", return_value=user):
            handled, result = self.bridge.handle_native_message(integration.WM_APPCOMMAND, 0, 14 << 16)
            self.assertTrue(handled)
            user.DefWindowProcW.assert_not_called()
            self.drain()
            user.DefWindowProcW.assert_called_once_with(self.bridge.hwnd, integration.WM_APPCOMMAND, 0, 14 << 16)
        event = QKeyEvent(QEvent.Type.KeyPress, Qt.Key.Key_MediaTogglePlayPause, Qt.KeyboardModifier.NoModifier)
        self.assertTrue(self.bridge.eventFilter(self.window, event))
        self.assertEqual(self.media.calls, [])

    def test_failure_is_reported_once_and_close_unregisters_callbacks(self):
        self.smtc.update_timeline_properties.side_effect = RuntimeError("native failure")
        self.bridge.refresh()
        self.bridge.refresh()
        self.assertEqual(sum("native failure" in message for message in self.media.messages), 1)
        self.smtc.remove_button_pressed.assert_called_once_with(11)
        self.smtc.remove_playback_position_change_requested.assert_called_once_with(12)
        self.bridge.command.emit("toggle", None)
        self.bridge.close()
        self.bridge.close()
        self.drain()
        self.assertEqual(self.media.calls, [])
        self.assertFalse(self.bridge.timer.isActive())

    def test_taskbar_reconnect_survives_old_explorer_cleanup_failure(self):
        self.bridge.handle_native_message(self.bridge.taskbar_message)
        self.drain()
        self.mock_taskbar.close.side_effect = RuntimeError("Explorer disconnected")
        self.bridge.handle_native_message(self.bridge.taskbar_message)
        self.drain()
        self.assertIs(self.bridge.taskbar, self.mock_taskbar)
        self.assertTrue(any("Explorer disconnected" in message for message in self.media.messages))


@unittest.skipUnless(sys.platform == "win32", "Native Windows desktop smoke test")
class WindowsNativeSmokeTests(unittest.TestCase):
    def test_real_smtc_thumbnail_registration_and_native_command_dispatch_without_audio(self):
        app = QApplication.instance() or QApplication([])
        if app.platformName() != "windows":
            self.skipTest("Native Windows Qt platform required")
        window = QMainWindow()
        window.setWindowTitle("7ZLAF native controls verification (silent fake player)")
        media = FakeMedia()
        window.show()
        bridge = integration.WindowsMediaIntegration(window, media)
        try:
            QTest.qWait(50)
            self.assertIsNotNone(bridge.smtc, media.messages)
            self.assertTrue(bridge.smtc.is_enabled, media.messages)
            self.assertEqual(bridge.smtc.display_updater.music_properties.title, "Test title")
            self.assertEqual(bridge.smtc.display_updater.music_properties.artist, "Test artist")
            self.assertIsNotNone(bridge.smtc.display_updater.thumbnail)
            for _ in range(60):
                QTest.qWait(50)
                if bridge.taskbar is not None:
                    break
            self.assertIsNotNone(bridge.taskbar, media.messages)
            self.assertTrue(bridge.taskbar.added, media.messages)
            self.assertEqual(len(bridge.taskbar.icons), 4)
            user = ctypes.WinDLL("user32", use_last_error=True)
            user.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
            user.PostMessageW.restype = wintypes.BOOL
            for identifier in integration.BUTTON_IDS:
                self.assertTrue(user.PostMessageW(bridge.hwnd, integration.WM_COMMAND,
                                                 (integration.THBN_CLICKED << 16) | identifier, 0))
            QTest.qWait(100)
            self.assertEqual([call[:2] for call in media.calls],
                             [("skip", -1), ("toggle", None), ("skip", 1)])
            from winrt.windows.media import MediaPlaybackStatus
            self.assertEqual(bridge.smtc.playback_status, MediaPlaybackStatus.PLAYING)
            self.assertEqual(bridge.taskbar.last_state, (True, True, False))
            media.queue.paths.clear()
            media.path = None
            media.meta = {}
            media.changed.emit()
            self.assertFalse(bridge.smtc.is_enabled)
            from winrt.windows.media import MediaPlaybackType
            self.assertEqual(bridge.smtc.display_updater.type, MediaPlaybackType.UNKNOWN)
            self.assertFalse(any("failed" in message or "unavailable" in message for message in media.messages), media.messages)
            print("Native evidence: GetForWindow + metadata/artwork/timeline; real TaskbarButtonCreated; "
                  "ThumbBarAddButtons/UpdateButtons; 3 PostMessage WM_COMMAND clicks; queue clear; no audio engine.")
        finally:
            bridge.close()
            window.close()
        self.assertIsNone(bridge.smtc)
        self.assertIsNone(bridge.taskbar)
        self.assertFalse(bridge.timer.isActive())

    def test_preview_window_connects_once_and_closes_native_controls(self):
        import tempfile
        from PySide6.QtCore import QSettings
        from qt_preview import PreviewWindow
        from test_media_ui import SilentOutput
        from test_media_services import write_wav
        from media_services import classic_core
        from winrt.windows.media import MediaPlaybackStatus
        app = QApplication.instance() or QApplication([])
        if app.platformName() != "windows":
            self.skipTest("Native Windows Qt platform required")
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "Native controls.wav"
            write_wav(path, 44100 * 3)
            window = PreviewWindow(QSettings(str(Path(directory) / "settings.ini"), QSettings.Format.IniFormat))
            core = classic_core()
            with patch.object(core.sd, "OutputStream", SilentOutput):
                try:
                    window.show()
                    bridge = window.windows_media
                    self.assertIsNotNone(bridge)
                    window.hide()
                    window.show()
                    self.assertIs(window.windows_media, bridge)
                    window.audio_queue.add_files([path])
                    bridge.command.emit("play", None)
                    for _ in range(160):
                        QTest.qWait(25)
                        if window.media.path is not None and not window.media.jobs and bridge.taskbar is not None:
                            break
                    self.assertEqual(window.media.path, path)
                    self.assertIsNotNone(bridge.smtc)
                    self.assertIsNotNone(bridge.taskbar)
                    self.assertTrue(bridge.taskbar.added)
                    bridge.command.emit("pause", None)
                    QTest.qWait(30)
                    window.media.seek(0)
                    self.assertEqual(window.media.playback_state, "paused")
                    self.assertEqual(bridge.smtc.playback_status, MediaPlaybackStatus.PAUSED)
                    bridge.command.emit("stop", None)
                    QTest.qWait(30)
                    self.assertEqual(bridge.smtc.playback_status, MediaPlaybackStatus.STOPPED)
                    window.clear_queue()
                    self.assertFalse(bridge.smtc.is_enabled)
                finally:
                    window.media.cancel_jobs()
                    for _ in range(160):
                        if not window.media.jobs:
                            break
                        QTest.qWait(25)
                    window.close()
                self.assertTrue(bridge.closed)
                self.assertIsNone(bridge.smtc)
                self.assertIsNone(bridge.taskbar)
                self.assertFalse(window.media.engine._writer_thread.is_alive())


if __name__ == "__main__":
    unittest.main()
