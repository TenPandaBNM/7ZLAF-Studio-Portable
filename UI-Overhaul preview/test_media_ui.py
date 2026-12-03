import os
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QEvent, QSettings, Qt
from PySide6.QtGui import QImage, QColor
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication, QLabel

from media_services import classic_core
from qt_preview import AlbumArt, GlassBackground, PreviewWindow, SpectrumPreview
from test_media_services import write_wav


class SilentOutput:
    """Exercise the classic render loop without changing the developer's audio output."""

    def __init__(self, **options):
        self.samplerate = options["samplerate"]
        self.device = options.get("device")

    def start(self):
        pass

    def write(self, samples):
        time.sleep(len(samples) / self.samplerate)
        return False

    def stop(self):
        pass

    def close(self):
        pass


class MediaUITests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name)
        self.track = self.root / "First.wav"
        write_wav(self.track, 44100 * 3)
        self.second = self.root / "Second.wav"
        write_wav(self.second, 44100 * 3)
        image = QImage(8, 8, QImage.Format.Format_RGB32)
        image.fill(QColor("red"))
        image.save(str(self.root / "cover.png"))
        self.audio_monitor_patch = patch("qt_preview.AudioDeviceMonitor.start")
        self.audio_monitor_patch.start()
        self.addCleanup(self.audio_monitor_patch.stop)
        self.window = PreviewWindow(QSettings(str(self.root / "settings.ini"), QSettings.Format.IniFormat))
        self.window.disc_page.monitor_timer.stop()
        self.errors = []
        self.popup = patch.object(self.window, "show_message", side_effect=lambda *args: self.errors.append(args[3]))
        self.popup.start()
        self.core = classic_core()
        self.output = patch.object(self.core.sd, "OutputStream", SilentOutput)
        self.output.start()
        self.pulse_output = patch.object(self.core, "PulseOutputStream", SilentOutput, create=True)
        self.pulse_output.start()
        self.window.audio_queue.add_files([self.track, self.second])
        self.window.update_queue_view()

    def tearDown(self):
        self.window.media.cancel_jobs()
        self.wait_jobs()
        self.window.close()
        self.output.stop()
        self.pulse_output.stop()
        self.popup.stop()
        self.window.deleteLater()
        self.app.sendPostedEvents(None, QEvent.Type.DeferredDelete)
        self.app.processEvents()
        self.directory.cleanup()

    def wait_jobs(self):
        deadline = time.monotonic() + 8
        while self.window.media.jobs and time.monotonic() < deadline:
            QTest.qWait(20)
        self.assertFalse(self.window.media.jobs)

    def test_conversion_and_ripping_share_one_task_slot(self):
        started = threading.Event()
        release = threading.Event()
        def operation(cancel, progress):
            started.set()
            if not release.wait(5):
                raise RuntimeError("Timed out waiting for test release")
            return "done"
        try:
            self.assertTrue(self.window.media.run_job("Task", operation, lambda result: None))
            self.assertTrue(started.wait(2))
            self.assertFalse(self.window.single_conversion.start.isEnabled())
            self.assertFalse(self.window.batch_conversion.start.isEnabled())
            self.assertTrue(all(not button.isEnabled() for button in self.window.disc_page.buttons))
            self.assertFalse(self.window.media.run_job("Task", operation, lambda result: None))
        finally:
            release.set()
        self.wait_jobs()
        self.assertTrue(self.window.single_conversion.start.isEnabled())
        self.assertTrue(self.window.batch_conversion.start.isEnabled())
        self.assertTrue(all(button.isEnabled() for button in self.window.disc_page.buttons))

    def test_shared_selection_is_enabled_persisted_and_used_by_playback(self):
        from media_services import output_device_key
        device = {"index": 7, "hw_id": "", "hostapi": "Test API", "is_wasapi": False,
                  "is_alsa_hw": False, "label": "[Test API] Shared DAC"}
        panel = self.window.linux_output
        self.assertFalse(self.window.media.exclusive)
        self.assertTrue(panel.devices.isEnabled())
        with patch.object(self.core, "list_audio_output_devices", return_value=[device]), \
             patch.object(self.core.sd, "OutputStream", side_effect=SilentOutput) as output:
            panel.refresh_devices()
            self.wait_jobs()
            panel.devices.setCurrentIndex(1)
            key = output_device_key(device)
            self.assertEqual(self.window.media.output_hw_id, key)
            self.assertEqual(panel.settings.value(panel.device_key), key)
            self.assertEqual(self.window.media.resolve_output(), device)
            self.window.media.play_index(0)
            self.wait_jobs()
            deadline = time.monotonic() + 3
            while not output.called and time.monotonic() < deadline:
                QTest.qWait(20)
            self.assertEqual(self.errors, [])
            self.assertEqual(output.call_args.kwargs["device"], 7)
            self.assertFalse(self.window.media.engine.get_output_status()[1])
            self.window.media.stop()

    def test_saved_shared_endpoint_resolves_new_index_not_default_or_ambiguous(self):
        from media_services import output_device_key
        device = {"index": 7, "hw_id": "", "hostapi": "Test API", "label": "Shared DAC"}
        self.window.media.configure_output(False, output_device_key(device))
        moved = dict(device, index=12)
        with patch.object(self.core, "list_audio_output_devices", return_value=[moved]):
            self.assertEqual(self.window.media.resolve_output()["index"], 12)
        for available in ([], [device, moved]):
            with self.subTest(devices=available), \
                 patch.object(self.core, "list_audio_output_devices", return_value=available):
                with self.assertRaisesRegex(RuntimeError, "unavailable or ambiguous"):
                    self.window.media.resolve_output()
        self.window.media.configure_output(False, "")
        self.assertIsNone(self.window.media.resolve_output()["index"])

    @unittest.skipUnless(sys.platform == "win32", "Windows WASAPI settings")
    def test_wasapi_selection_opens_exclusive_and_disables_volume(self):
        device = {"index": 7, "hw_id": "Test DAC", "is_wasapi": True, "label": "[WASAPI] Test DAC"}
        panel = self.window.linux_output
        with patch.object(self.core, "list_audio_output_devices", return_value=[device]), \
             patch.object(self.core.sd, "WasapiSettings"), \
             patch.object(self.core.sd, "RawOutputStream", SilentOutput):
            panel.refresh_devices()
            self.wait_jobs()
            panel.devices.setCurrentIndex(1)
            self.window.placeholder_toggles["exclusive_var"].setChecked(True)
            self.assertTrue(self.window.media.exclusive)
            self.assertEqual(self.window.media.output_hw_id, "Test DAC")
            self.assertTrue(all(not controls["volume"].isEnabled() for controls in self.window.transports if "volume" in controls))
            self.window.media.play_index(0)
            self.wait_jobs()
            deadline = time.monotonic() + 3
            while not self.window.media.engine.get_output_status()[1] and not self.errors and time.monotonic() < deadline:
                QTest.qWait(20)
            self.assertEqual(self.errors, [])
            self.assertTrue(self.window.media.engine.get_output_status()[1])
            self.assertIn("WASAPI exclusive", self.window.media.engine.get_output_status()[0])
            self.window.media.stop()

    def test_equalizer_reaches_engine_before_and_during_playback(self):
        self.window.eq_sliders[2].setValue(6)
        self.window.media.play_index(0)
        self.wait_jobs()
        self.assertEqual(self.errors, [])
        engine = self.window.media.engine
        self.assertEqual(engine.eq_gains[2], 6)
        self.assertIsNotNone(engine.eq_H)
        self.window.placeholder_toggles["eq_on_var"].setChecked(False)
        self.assertFalse(engine.eq_enabled)
        self.assertIsNone(engine.eq_H)
        self.window.eq_sliders[2].setValue(-4)
        self.window.placeholder_toggles["eq_on_var"].setChecked(True)
        self.assertEqual(engine.eq_gains[2], -4)
        self.assertIsNotNone(engine.eq_H)

    def test_playback_metadata_artwork_controls_seek_next_and_clear_are_shared(self):
        self.window.media.play_index(0)
        self.wait_jobs()
        self.assertEqual(self.errors, [])
        self.assertEqual(self.window.media.path, self.track)
        self.assertEqual(self.window.media.meta["sample_rate"], 44100)
        deadline = time.monotonic() + 3
        while self.window.media.engine.get_time() == 0 and not self.errors and time.monotonic() < deadline:
            QTest.qWait(20)
        self.assertEqual(self.errors, [])
        self.assertGreater(self.window.media.engine.get_time(), 0)
        for controls in self.window.transports:
            self.assertEqual(controls["play"].accessibleName(), "Pause")
            self.assertTrue(controls["stop"].isEnabled())
        for label in self.window.findChildren(QLabel, "currentTrack"):
            self.assertEqual(label.text(), "First")
            self.assertEqual(label.textFormat(), Qt.TextFormat.PlainText)
        artworks = self.window.findChildren(AlbumArt)
        self.assertTrue(all(art.artwork.toImage() == artworks[0].artwork.toImage() for art in artworks))
        self.assertEqual(artworks[0].artwork.toImage().pixelColor(0, 0), QColor("red"))
        self.window.transports[1]["play"].click()
        self.assertFalse(self.window.media.engine.playing)
        self.assertTrue(all(controls["play"].accessibleName() == "Play" for controls in self.window.transports))
        self.window.transports[0]["progress"].setValue(1000)
        self.assertAlmostEqual(self.window.media.engine.get_time(), 1, delta=0.01)
        self.window.transports[0]["volume"].setValue(23)
        self.assertAlmostEqual(self.window.media.engine.volume, 0.23)
        self.assertEqual(self.window.transports[2]["volume"].value(), 23)
        self.window.transports[2]["next"].click()
        self.wait_jobs()
        self.assertEqual(self.window.media.path, self.second)
        self.window.clear_queue()
        self.assertIsNone(self.window.media.path)
        self.assertFalse(self.window.media.engine.playing)
        self.assertTrue(all(label.text() == "No track loaded" for label in self.window.findChildren(QLabel, "currentTrack")))
        self.assertNotEqual(artworks[0].artwork.toImage().pixelColor(0, 0), QColor("red"))

    def test_spectrum_updates_at_30hz_without_repainting_hidden_player(self):
        self.window.show()
        updates = []
        self.window.media.spectrum.connect(lambda samples, rate: updates.append((samples, rate)))
        self.window.media.play_index(0)
        self.wait_jobs()
        updates.clear()
        QTest.qWait(700)
        self.assertGreaterEqual(len(updates), 12)
        self.assertLessEqual(self.window.media.visual_timer.interval(), 34)
        self.assertEqual(updates[-1][1], 44100)
        self.assertEqual(updates[-1][0].shape, (4096, self.window.media.meta["channels"]))
        with patch.object(self.window.full_screen_player.findChild(SpectrumPreview), "set_levels") as hidden:
            self.window.update_spectrum(*updates[-1])
            hidden.assert_not_called()
        self.assertEqual(self.errors, [])

    def test_track_end_advances_queue_then_stops_without_wrapping(self):
        self.window.media.play_index(0)
        self.wait_jobs()
        self.window.media.seek(2900)
        deadline = time.monotonic() + 5
        while self.window.media.path != self.second and time.monotonic() < deadline:
            QTest.qWait(20)
        self.wait_jobs()
        self.assertEqual(self.window.media.path, self.second)
        self.window.media.seek(2900)
        deadline = time.monotonic() + 5
        while self.window.media.engine.playing and time.monotonic() < deadline:
            QTest.qWait(20)
        QTest.qWait(200)
        self.assertFalse(self.window.media.engine.playing)
        self.assertEqual(self.window.media.path, self.second)
        self.assertEqual(self.errors, [])

    def test_output_device_failure_reaches_visible_error(self):
        with patch.object(self.core.sd, "OutputStream", side_effect=RuntimeError("no device")), \
             patch.object(self.core, "PulseOutputStream", side_effect=RuntimeError("no pulse device"), create=True):
            self.window.media.play_index(0)
            self.wait_jobs()
            deadline = time.monotonic() + 3
            while not self.errors and time.monotonic() < deadline:
                QTest.qWait(20)
        self.assertTrue(self.errors)
        self.assertIn("Audio output failed", self.errors[0])
        self.assertIn("Audio output failed", self.window.activity.text())
        self.assertFalse(self.window.media.engine.playing)

    def test_cd_page_selection_calls_rip_service_without_touching_hardware(self):
        page = self.window.disc_page
        toc = {"device": "test-device", "leadout_lba": 1,
               "tracks": [{"track": 1, "sectors": 1, "duration": 1 / 75}]}
        page.disc_loaded(toc)
        output = self.root / "rips"
        output.mkdir()
        page.output.setText(str(output))
        def fake_rip(*args, **kwargs):
            write_wav(output / "Track 01.wav", 588)
            return "Ripped 1 track"
        with patch("media_pages.rip_tracks", side_effect=fake_rip) as rip:
            page.rip()
            self.wait_jobs()
        rip.assert_called_once()
        self.assertEqual(rip.call_args.args[1], toc["tracks"])
        self.assertTrue(rip.call_args.kwargs["save_log"])
        self.assertIn(output / "Track 01.wav", self.window.audio_queue.paths)
        self.assertIn("Ripped 1 track", self.window.activity.text())
        self.assertEqual(self.window.media.playback_state, "stopped")

    def test_metadata_editor_loads_and_saves_verified_copy(self):
        page = self.window.metadata_editor
        source = self.root / "source.7ZLAF"
        source.touch()
        with patch("media_pages.read_v5_metadata", return_value=({"title": "Before", "artist": "Artist"}, b"")):
            page.load_source(str(source))
            self.wait_jobs()
        self.assertEqual(page.entries["title"].text(), "Before")
        page.entries["title"].setText("After")
        page.output.setText(str(self.root / "edited.7ZLAF"))
        with patch("media_pages.save_v5_metadata_copy", return_value=str(self.root / "edited.7ZLAF")) as save:
            page.save_copy()
            self.wait_jobs()
        self.assertEqual(save.call_args.args[2]["title"], "After")
        self.assertTrue(save.call_args.args[3])
        self.assertTrue(save.call_args.args[6])
        self.assertIn("Saved verified metadata copy", self.window.activity.text())

    def test_player_and_ripper_load_selected_drive_and_wait_for_disc(self):
        page = self.window.disc_page
        page.drives.addItem("test-device")
        self.window.cd_auto_metadata_checkbox.setChecked(False)
        self.window.placeholder_toggles["cd_auto_load_var"].setChecked(False)
        track = {"track": 1, "sectors": 1, "start_lba": 0, "duration": 1 / 75}
        toc = {"device": "test-device", "leadout_lba": 1, "tracks": [track]}
        for action, expect_queue in ((page.scan, False), (self.window.load_cd_from_player, True)):
            with self.subTest(action=action.__name__):
                page.clear_disc(device="test-device")
                with patch("media_services.disc_presence", side_effect=["empty", "pending", "ready"]), \
                     patch.object(self.core, "close_optical_tray", return_value=(True, "closed")) as close, \
                     patch.object(self.core, "read_cd_toc", return_value=toc) as read:
                    action()
                    self.wait_jobs()
                close.assert_called_once_with("test-device")
                read.assert_called_once_with("test-device")
                self.assertIs(page.toc, toc)
                self.assertEqual(self.window.audio_queue.has_cd_tracks(), expect_queue)
        page.artist_entry.setText("Manual artist")
        with patch("media_services.disc_presence", side_effect=["empty", "ready"]), \
             patch.object(self.core, "close_optical_tray", return_value=(True, "closed")) as close, \
             patch.object(self.core, "read_cd_toc", return_value=toc):
            self.window.load_cd_from_player()
            self.wait_jobs()
        close.assert_called_once_with("test-device")
        self.assertEqual(page.artist_entry.text(), "Manual artist")
        replacement = {"device": "test-device", "leadout_lba": 2, "tracks": [track]}
        with patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=replacement):
            self.window.load_cd_from_player()
            self.wait_jobs()
        self.assertIs(page.toc, replacement)
        self.assertEqual(page.artist_entry.text(), "")
        self.assertTrue(self.window.audio_queue.has_cd_tracks())
        page.clear_disc(device="test-device")
        with patch("media_services.disc_presence", return_value="empty"), \
             patch.object(self.core, "close_optical_tray", return_value=(False, "drive blocked")), \
             patch.object(self.core, "read_cd_toc") as read:
            self.window.load_cd_from_player()
            self.wait_jobs()
        read.assert_not_called()
        self.assertIn("drive blocked", self.errors[-1])
        self.assertIsNone(page.toc)

    def test_auto_cd_lookup_runs_once_per_insertion_and_respects_disable(self):
        page = self.window.disc_page
        page.drives.addItem("test-device")
        tracks = [{"track": 1, "sectors": 1, "start_lba": 0, "duration": 1 / 75, "title": "Track 01"}]
        toc = {"device": "test-device", "leadout_lba": 1, "tracks": tracks}
        metadata = {"artist": "Artist", "album": "Album", "source": "Test", "tracks": [{"title": "Song"}]}
        with patch("media_pages.disc_presence", side_effect=["empty", "ready", "ready", "ready", "empty", "ready", "ready", "empty", "ready"]) as presence, \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "fetch_cd_metadata_and_art_full", return_value=metadata) as lookup:
            page.poll_disc()
            self.wait_jobs()
            self.assertEqual(lookup.call_count, 0)
            page.poll_disc()
            self.wait_jobs()
            self.assertEqual(lookup.call_count, 1)
            self.assertEqual(page.table.item(0, 3).text(), "Song")
            page.poll_disc()
            self.wait_jobs()
            self.assertEqual(lookup.call_count, 1)
            page.poll_disc()
            self.wait_jobs()
            self.assertIsNone(page.toc)
            page.poll_disc()
            self.wait_jobs()
            self.assertEqual(lookup.call_count, 2)
            # Disabling cd_auto_load_var still polls drive for Ripper, while cd_auto_metadata_checkbox gates online lookup
            self.window.placeholder_toggles["cd_auto_load_var"].setChecked(False)
            self.window.cd_auto_metadata_checkbox.setChecked(False)
            page.poll_disc()  # empty -> clears
            self.wait_jobs()
            self.window.clear_queue()
            page.poll_disc()  # ready -> detects disc for Ripper, does NOT queue in Player, does NOT lookup online
            self.wait_jobs()
            self.assertIs(page.toc, toc)
            self.assertFalse(self.window.audio_queue.has_cd_tracks())
            self.assertEqual(presence.call_count, 9)
            self.assertEqual(lookup.call_count, 2)

    def test_auto_cd_timer_discovers_drive_and_reports_lookup_failure_once(self):
        page = self.window.disc_page
        track = {"track": 1, "sectors": 1, "start_lba": 0, "duration": 1 / 75, "title": "Track 01"}
        toc = {"device": "test-device", "leadout_lba": 1, "tracks": [track]}
        with patch.object(self.core, "detect_optical_drives", return_value=["test-device"]), \
             patch("media_pages.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "fetch_cd_metadata_and_art_full", return_value=None) as lookup:
            page.monitor_timer.start(30)
            deadline = time.monotonic() + 3
            while not self.errors and time.monotonic() < deadline:
                QTest.qWait(20)
            page.monitor_timer.stop()
            self.wait_jobs()
            self.assertEqual(page.drives.currentText(), "test-device")
            self.assertIn("No CD metadata", self.errors[-1])
            self.assertIs(page.toc, toc)
            page.poll_disc()
            self.wait_jobs()
            self.assertEqual(lookup.call_count, 1)

    def test_auto_cd_lookup_does_not_apply_results_to_replaced_disc(self):
        page = self.window.disc_page
        page.drives.addItem("test-device")
        track = {"track": 1, "sectors": 1, "start_lba": 0, "duration": 1 / 75, "title": "Track 01"}
        first = {"device": "test-device", "leadout_lba": 1, "tracks": [track]}
        second = {"device": "test-device", "leadout_lba": 2, "tracks": [track]}
        with patch("media_pages.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", side_effect=[first, second]), \
             patch.object(self.core, "fetch_cd_metadata_and_art_full", return_value={"tracks": [{"title": "Wrong"}]}) as lookup:
            page.poll_disc()
            self.wait_jobs()
        lookup.assert_called_once()
        self.assertIsNone(page.toc)
        self.assertIsNone(page.detected_signature)

    def test_disc_online_lookup_displays_metadata_without_changing_rip_tracks(self):
        page = self.window.disc_page
        tracks = [{"track": 1, "sectors": 1, "start_lba": 0, "duration": 1 / 75, "title": "Track 01"}]
        toc = {"device": "test-device", "leadout_lba": 1, "tracks": tracks}
        page.disc_loaded(toc)
        response = {"artist": "Artist", "album": "Album", "year": "2026", "source": "Test provider", "tracks": [{"title": "Online title"}]}
        with patch("media_pages.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "fetch_cd_metadata_and_art_full", return_value=response) as lookup:
            page.lookup_metadata()
            self.wait_jobs()
        lookup.assert_called_once_with(tracks, 1)
        self.assertEqual(page.table.item(0, 3).text(), "Online title")
        self.assertIn("Artist - Album - 2026", page.disc_metadata.text())
        self.assertEqual(tracks[0]["title"], "Track 01")
        self.assertIn("embedded in ripped WAV files", self.window.activity.text())
        with patch("media_pages.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "fetch_cd_metadata_and_art_full", return_value={"album": "Other", "tracks": []}):
            page.lookup_metadata()
            self.wait_jobs()
        self.assertIn("track count differs", self.window.activity.text())
        with patch("media_pages.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "fetch_cd_metadata_and_art_full", return_value=None):
            page.lookup_metadata()
            self.wait_jobs()
        self.assertIn("No CD metadata", self.errors[-1])

    def test_cd_artwork_setting_and_manual_lookup_disc_swap(self):
        page = self.window.disc_page
        track = {"track": 1, "sectors": 1, "start_lba": 0, "duration": 1 / 75}
        toc = {"device": "test-device", "leadout_lba": 1, "tracks": [track]}
        replacement = {"device": "test-device", "leadout_lba": 2, "tracks": [track]}
        page.disc_loaded(toc)
        response = {"album": "Album", "art_bytes": b"cover", "tracks": [{"title": "Song"}]}
        with patch("media_pages.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", side_effect=[toc, replacement]), \
             patch.object(self.core, "fetch_cd_metadata_and_art_full", return_value=response):
            page.lookup_metadata()
            self.wait_jobs()
        self.assertIn("disc changed during lookup", self.errors[-1])
        self.assertEqual(page.disc_artwork, b"")
        page.display_metadata(toc, response)
        self.assertEqual(page.disc_artwork, b"cover")
        page.display_metadata(toc, {"art_bytes": b"wrong", "tracks": []})
        self.assertEqual(page.disc_artwork, b"")
        self.assertIn("titles and artwork were not applied", self.window.activity.text())
        page.output.setText(str(self.root / "rips"))
        with patch("media_pages.rip_tracks", return_value="done"):
            page.rip()
            self.wait_jobs()
        self.assertIn("without artwork", self.window.activity.text())
        page.display_metadata(toc, response)
        with patch("media_pages.rip_tracks", return_value="done") as rip:
            page.rip()
            self.wait_jobs()
            self.assertEqual(rip.call_args.kwargs["artwork"], b"cover")
            self.window.placeholder_toggles["cd_embed_art_var"].setChecked(False)
            page.rip()
            self.wait_jobs()
            self.assertEqual(rip.call_args.kwargs["artwork"], b"")
        page.clear_disc()
        self.assertEqual(page.disc_artwork, b"")

    def test_auto_eject_success_and_failure_preserve_completed_rips(self):
        page = self.window.disc_page
        toc = {"device": "test-device", "leadout_lba": 1,
               "tracks": [{"track": 1, "sectors": 1, "duration": 1 / 75}]}
        output = self.root / "rips"
        output.mkdir()
        page.output.setText(str(output))
        page.disc_loaded(toc)
        self.window.placeholder_toggles["cd_eject_done_var"].setChecked(True)
        def fake_rip(*args, **kwargs):
            write_wav(output / "Track 01.wav", 588)
            return "Ripped 1 track"
        with patch("media_pages.rip_tracks", side_effect=fake_rip), \
             patch("media_pages.eject_disc", side_effect=RuntimeError("tray blocked")) as eject:
            page.rip()
            self.wait_jobs()
        eject.assert_called_once_with("test-device")
        self.assertIn("automatic ejection failed", self.errors[-1])
        self.assertIsNotNone(page.toc)
        self.assertIn(output / "Track 01.wav", self.window.audio_queue.paths)
        with patch("media_pages.rip_tracks", side_effect=fake_rip), \
             patch("media_pages.eject_disc", return_value="test success") as eject:
            page.rip()
            self.wait_jobs()
        eject.assert_called_once_with("test-device")
        self.assertIsNone(page.toc)
        self.assertIn("Ejected drive", self.window.activity.text())

    def test_manual_eject_failure_keeps_disc_visible(self):
        page = self.window.disc_page
        page.drives.addItem("test-device")
        toc = {"device": "test-device", "leadout_lba": 1,
               "tracks": [{"track": 1, "sectors": 1, "duration": 1 / 75}]}
        page.disc_loaded(toc)
        with patch.object(self.core, "eject_optical_drive", return_value=(False, "drive busy")):
            page.eject()
            self.wait_jobs()
        self.assertIs(page.toc, toc)
        self.assertIn("drive busy", self.errors[-1])

    def test_failed_cd_rip_does_not_load_partial_outputs(self):
        page = self.window.disc_page
        toc = {"device": "test-device", "leadout_lba": 1,
               "tracks": [{"track": 1, "sectors": 1, "duration": 1 / 75}]}
        page.disc_loaded(toc)
        page.output.setText(str(self.root / "rips"))
        original = self.window.audio_queue.paths
        with patch("media_pages.rip_tracks", side_effect=RuntimeError("rip failed")):
            page.rip()
            self.wait_jobs()
        self.assertEqual(self.window.audio_queue.paths, original)
        self.assertIn("rip failed", self.errors[-1])

    def test_conversion_page_passes_profile_and_tag_overrides_to_worker(self):
        page = self.window.single_conversion
        page.source.setText(str(self.track))
        page.output.setText(str(self.root / "encoded.7ZLAF"))
        page.title_entry.setText("Custom title")
        self.window.placeholder_toggles["embed_art_var"].setChecked(False)
        with patch("media_pages.convert_track", return_value="encoded.7ZLAF") as convert:
            page.start.click()
            self.wait_jobs()
        self.assertEqual(convert.call_args.args[2], "Fast")
        self.assertEqual(convert.call_args.args[5]["title"], "Custom title")
        self.assertFalse(convert.call_args.kwargs["embed_art"])
        self.assertIn("Conversion complete", self.window.activity.text())

    def test_batch_artwork_preference_reaches_worker(self):
        page = self.window.batch_conversion
        page.source.setText(str(self.root))
        page.output.setText(str(self.root.parent / "encoded-output"))
        self.window.placeholder_toggles["batch_embed_art_var"].setChecked(False)
        with patch("media_pages.convert_folder", return_value=("Converted 0 files", [])) as convert:
            page.start.click()
            self.wait_jobs()
        self.assertFalse(convert.call_args.kwargs["embed_art"])
        self.assertFalse(convert.call_args.kwargs["online_missing"])
        self.assertIsNone(convert.call_args.kwargs["tags"])
        self.assertTrue(convert.call_args.kwargs["return_outputs"])
        self.window.placeholder_toggles["batch_online_missing_var"].setChecked(True)
        self.window.placeholder_toggles["batch_override_tags_var"].setChecked(True)
        self.assertTrue(page.artist_entry.isEnabled())
        page.start.click()
        self.assertIn("Enter at least one batch tag override", self.errors[-1])
        page.artist_entry.setText(" Artist ")
        page.album_entry.setText("Album")
        page.year_entry.setText("2026")
        created = self.root / "converted.7ZLAF"
        created.touch()
        with patch("media_pages.convert_folder", return_value=("Converted 1 file", [str(created)])) as convert:
            page.start.click()
            self.wait_jobs()
        self.assertEqual(convert.call_args.kwargs["tags"], {"artist": "Artist", "album": "Album", "year": "2026"})
        self.assertTrue(convert.call_args.kwargs["online_missing"])
        self.assertIn(created, self.window.audio_queue.paths)
        self.assertEqual(self.window.media.playback_state, "stopped")
        before = self.window.audio_queue.paths
        with patch("media_pages.convert_folder", side_effect=RuntimeError("batch failed")):
            page.start.click()
            self.wait_jobs()
        self.assertEqual(self.window.audio_queue.paths, before)
        self.assertIn("batch failed", self.errors[-1])


    def test_loop_modes_shuffle_and_transport_sync(self):
        import random

        third = self.root / "Third.wav"
        fourth = self.root / "Fourth.wav"
        write_wav(third, 44100 * 2)
        write_wav(fourth, 44100 * 2)
        self.window.audio_queue.add_files([third, fourth])
        self.window.update_queue_view()
        self.window.media._rng = random.Random(7)

        # Verify Loop button cycles off -> all -> one -> off across main/mini/fullscreen transports
        main_loop = self.window.transports[0]["loop"]
        mini_loop = self.window.transports[1]["loop"]
        full_loop = self.window.transports[2]["loop"]
        main_shuffle = self.window.transports[0]["shuffle"]
        mini_shuffle = self.window.transports[1]["shuffle"]
        full_shuffle = self.window.transports[2]["shuffle"]

        self.assertEqual(self.window.media.loop_mode, "off")
        main_loop.click()
        self.assertEqual(self.window.media.loop_mode, "all")
        self.assertTrue(all(btn.isChecked() for btn in (main_loop, mini_loop, full_loop)))
        mini_loop.click()
        self.assertEqual(self.window.media.loop_mode, "one")
        self.assertEqual(mini_loop.text(), "↻ 1")
        self.assertEqual(full_loop.text(), "Loop: One")
        full_loop.click()
        self.assertEqual(self.window.media.loop_mode, "off")
        self.assertTrue(all(not btn.isChecked() for btn in (main_loop, mini_loop, full_loop)))

        # Deterministic shuffle visits all 4 tracks once without repeats and stops at cycle end when loop="off"
        main_shuffle.click()
        self.assertTrue(self.window.media.shuffle)
        self.assertTrue(all(btn.isChecked() for btn in (main_shuffle, mini_shuffle, full_shuffle)))
        self.window.media.play_index(0)
        self.wait_jobs()
        visited = [self.window.audio_queue.paths.index(self.window.media.path)]
        for _ in range(3):
            self.window.media.skip(1)
            self.wait_jobs()
            visited.append(self.window.audio_queue.paths.index(self.window.media.path))
        self.assertEqual(sorted(visited), [0, 1, 2, 3])
        # At end of shuffle cycle with loop="off", natural track-end stops instead of wrapping
        self.window.media.engine.playing = False
        self.window.media.engine.track_ended = True
        self.window.media.poll()
        self.assertEqual(self.window.media.playback_state, "stopped")

        # With loop="all", wrap-around reshuffles without immediately repeating the last track
        self.window.media.set_loop_mode("all")
        last_idx = self.window.audio_queue.paths.index(self.window.media.path)
        self.window.media.skip(1)
        self.wait_jobs()
        self.assertNotEqual(self.window.audio_queue.paths.index(self.window.media.path), last_idx)

        # With loop="one", engine.loop_track is armed for single-track repeat
        self.window.media.set_loop_mode("one")
        self.assertTrue(self.window.media.engine.loop_track)
        self.window.media.stop()

    def test_clear_queue_button_cancels_inflight_decode_and_stops_active_playback(self):
        from PySide6.QtWidgets import QPushButton

        clear_inspector = self.window.findChild(QPushButton, "clearPlayerQueue")
        self.assertIsNotNone(clear_inspector)
        self.assertTrue(clear_inspector.isEnabled())

        # 1. Clear while playing stops playback and empties queue
        self.window.media.play_index(0)
        self.wait_jobs()
        self.assertEqual(self.window.media.playback_state, "playing")
        clear_inspector.click()
        self.assertEqual(self.window.audio_queue.paths, ())
        self.assertEqual(self.window.media.playback_state, "stopped")
        self.assertFalse(clear_inspector.isEnabled())

        # 2. Clear while Decode is in flight cancels pending decode and never starts playback
        self.window.audio_queue.add_files([self.track, self.second])
        self.window.update_queue_view()
        decode_started = threading.Event()
        release_decode = threading.Event()
        from media_services import decode_track as real_decode

        def slow_decode(p, cancel=None, progress=None):
            decode_started.set()
            release_decode.wait(3)
            return real_decode(p, cancel, progress)

        with patch("media_controller.decode_track", side_effect=slow_decode):
            self.window.media.play_index(0)
            self.assertTrue(decode_started.wait(2))
            self.assertIsNotNone(self.window.media.pending_path)
            clear_inspector.click()
            release_decode.set()
            self.wait_jobs()

        self.assertEqual(self.window.audio_queue.paths, ())
        self.assertIsNone(self.window.media.pending_path)
        self.assertEqual(self.window.media.playback_state, "stopped")
        self.assertFalse(self.window.media.engine.playing)

    def test_direct_cd_playback_coordinates_drive_and_reports_unconcealed_read_errors(self):
        import numpy as np
        from media_services import open_direct_cd_track as orig_open

        page = self.window.disc_page
        page.drives.clear()
        page.drives.addItem("E:")
        toc = {
            "device": "E:",
            "leadout_lba": 2000,
            "tracks": [
                {"track": 1, "start_lba": 0, "sectors": 30, "duration": 30 / 75.0, "is_audio": True, "title": "Track One"},
                {"track": 2, "start_lba": 30, "sectors": 30, "duration": 30 / 75.0, "is_audio": True, "title": "Track Two"},
            ],
        }
        page.disc_loaded(toc)

        good_pcm = lambda lba, count: np.zeros((count * 588, 2), dtype="<i2").tobytes()

        with patch("media_services.disc_presence", return_value="ready"),              patch.object(self.core, "read_cd_toc", return_value=toc),              patch(
                 "media_controller.open_direct_cd_track",
                 side_effect=lambda *args, **kw: orig_open(*args, reader=good_pcm, **kw),
             ):
            self.window.play_cd_now()
            self.wait_jobs()
            self.assertTrue(self.window.audio_queue.has_cd_tracks())
            self.assertTrue(self.window.media.uses_cd_device("E:"))
            self.assertEqual(self.window.media.playback_state, "playing")

            # Starting a rip while direct CD playback holds the drive is blocked cleanly
            page.output.setText(str(self.root / "rips"))
            page.rip()
            self.assertIn("Stop direct CD playback", self.errors[-1])

            # Eject releases direct CD playback first and calls eject_disc cleanly
            with patch("media_pages.eject_disc", return_value="tray opened") as eject_mock:
                page.eject()
                self.wait_jobs()
                eject_mock.assert_called_once_with("E:")
            self.assertFalse(self.window.media.uses_cd_device("E:"))

        # Verify rip passes read_offset, use_ctdb, and use_c2 to rip_tracks
        page.disc_loaded(toc)
        page.output.setText(str(self.root / "rips"))
        self.window.placeholder_toggles["cd_ctdb_var"].setChecked(True)
        self.window.placeholder_toggles["cd_use_c2_var"].setChecked(True)
        page.read_offset_spin.setValue(48)
        with patch("media_pages.rip_tracks", return_value="Ripped 2 tracks") as rip_mock:
            page.rip()
            self.wait_jobs()
        self.assertTrue(rip_mock.call_args.kwargs["use_ctdb"])
        self.assertTrue(rip_mock.call_args.kwargs["use_c2"])
        self.assertEqual(rip_mock.call_args.kwargs["read_offset"], 48)

    def test_encoder_backend_selector_switches_single_and_batch_conversion_end_to_end(self):
        import concurrent.futures

        def wait_python_jobs():
            deadline = time.monotonic() + 15
            while self.window.media.jobs and time.monotonic() < deadline:
                time.sleep(0.01)
                self.app.processEvents()
            self.assertFalse(self.window.media.jobs)

        from low_end_encoder import DEFAULT_ENCODER_BACKEND, ENCODER_BACKEND_V6_POTATO

        wait_python_jobs()
        combo = self.window.encoder_backend_combo
        self.assertEqual(combo.currentData(), DEFAULT_ENCODER_BACKEND)
        self.assertIn("V6 - Standard (8 Threads mode)", self.window.single_conversion.notice.text())
        self.assertIn("V6 - Standard (8 Threads mode)", self.window.batch_conversion.notice.text())

        # Explicit classic remains selectable and updates notices
        combo.setCurrentIndex(combo.findData("classic"))
        self.assertEqual(combo.currentData(), "classic")
        self.assertIn("Standard v5 (multi-core) classic encoder", self.window.single_conversion.notice.text())
        self.assertIn("Standard v5 (multi-core) classic encoder", self.window.batch_conversion.notice.text())

        # Switch Settings > Conversion selector to V6 Potato (single-worker successor to low_end)
        combo.setCurrentIndex(combo.findData(ENCODER_BACKEND_V6_POTATO))
        self.assertEqual(combo.currentData(), ENCODER_BACKEND_V6_POTATO)
        self.assertIn("V6 - Potato (1 Thread Mode)", self.window.single_conversion.notice.text())
        self.assertIn("V6 - Potato (1 Thread Mode)", self.window.batch_conversion.notice.text())

        single_src = self.root / "SingleIn.wav"
        orig_track_pcm = write_wav(single_src, 8192)
        single_out = self.root / "SingleLowEnd.7ZLAF"
        self.window.single_conversion.source.setText(str(single_src))
        self.window.single_conversion.output.setText(str(single_out))
        self.window.single_conversion.title_entry.setText("LowEnd Single")
        self.window.single_conversion.artist_entry.setText("Tester")

        batch_src = self.root / "album_in"
        batch_src.mkdir()
        t1_pcm = write_wav(batch_src / "01 A.wav", 4096)
        t2_pcm = write_wav(batch_src / "02 B.wav", 4096)
        batch_dst = self.root / "album_out"

        with patch.object(
            concurrent.futures,
            "ProcessPoolExecutor",
            side_effect=AssertionError("low_end UI conversion must not spawn ProcessPoolExecutor"),
        ), patch.object(
            self.core,
            "encode_audio_to_7zlaf_v5",
            side_effect=AssertionError("classic encoder must not run when low_end is selected"),
        ):
            self.window.single_conversion.convert()
            wait_python_jobs()
            self.assertEqual(self.errors, [])
            self.assertTrue(single_out.exists())
            meta_s, pcm_s = self.core.decode_7zlaf(str(single_out))
            self.assertEqual(pcm_s, orig_track_pcm)
            self.assertEqual(meta_s["tags"]["title"], "LowEnd Single")
            self.assertEqual(meta_s["tags"]["artist"], "Tester")

            self.window.clear_queue()
            self.window.batch_conversion.source.setText(str(batch_src))
            self.window.batch_conversion.output.setText(str(batch_dst))
            self.window.batch_conversion.convert()
            wait_python_jobs()
            self.assertEqual(self.errors, [])

        out_a = batch_dst / "01 A.7ZLAF"
        out_b = batch_dst / "02 B.7ZLAF"
        self.assertTrue(out_a.exists() and out_b.exists())
        self.assertEqual(self.core.decode_7zlaf(str(out_a))[1], t1_pcm)
        self.assertEqual(self.core.decode_7zlaf(str(out_b))[1], t2_pcm)
        self.assertEqual(self.window.audio_queue.paths, (out_a, out_b))

        # Verify queued low_end output plays cleanly through the classic playback engine
        self.window.media.play_index(0)
        wait_python_jobs()
        self.assertEqual(self.errors, [])
        self.assertEqual(self.window.media.path, out_a)
        self.window.media.stop()

    def test_conversion_pages_lookup_album_metadata_and_cover_before_encoding(self):
        import io
        import PIL.Image
        from media_services import Cancellation, lookup_conversion_metadata
        image = PIL.Image.new("RGB", (8, 8), "blue")
        stream = io.BytesIO()
        image.save(stream, format="PNG")
        artwork = stream.getvalue()
        tags = {"title": "First", "artist": "Artist", "album": "Album", "year": "2026"}
        hits = [{**tags, "art_urls": ["https://example.com/cover.png"]}]
        with patch.object(self.core, "extract_any_metadata_and_art", return_value=({"title": "First", "artist": "Artist"}, b"", None)), \
             patch.object(self.core, "search_itunes_online", return_value=hits) as search, \
             patch.object(self.core, "fetch_first_available_art", return_value=artwork):
            self.assertEqual(lookup_conversion_metadata(self.track, False, {}, True, Cancellation(), lambda _: None), (tags, artwork))
            self.assertEqual(lookup_conversion_metadata(self.root, True, {}, True, Cancellation(), lambda _: None), (tags, artwork))
            self.assertEqual(search.call_count, 2)
        for batch, page in ((False, self.window.single_conversion), (True, self.window.batch_conversion)):
            with self.subTest(batch=batch):
                page.source.setText(str(self.root if batch else self.track))
                with patch("media_pages.lookup_conversion_metadata", return_value=(tags, artwork)) as lookup:
                    page.lookup.click()
                    self.wait_jobs()
                    lookup.assert_called_once()
                self.assertEqual(page.album_entry.text(), "Album")
                self.assertEqual(page.year_entry.text(), "2026")
                self.assertEqual(page.lookup_artwork, artwork)
                self.assertFalse(page.art_preview.pixmap().isNull())
                if batch:
                    self.assertTrue(page.override_tags.isChecked())
                page.output.setText(str(self.root / ("Output" if batch else "Output.7ZLAF")))
                service = "media_pages.convert_folder" if batch else "media_pages.convert_track"
                result = ("done", []) if batch else "done"
                with patch(service, return_value=result) as convert:
                    page.convert()
                    self.wait_jobs()
                    self.assertEqual(convert.call_args.kwargs["artwork_bytes"], artwork)
                    if batch:
                        self.assertEqual(convert.call_args.kwargs["tags"]["album"], "Album")
                    else:
                        self.assertEqual(convert.call_args.args[5]["album"], "Album")
                page.source.setText("changed")
                self.assertIsNone(page.lookup_artwork)
        self.assertEqual(self.errors, [])

    def test_beta6_cd_player_controls_manual_edit_propagation_and_immediate_eject_invalidation(self):
        import io
        import threading
        import PIL.Image
        from PySide6.QtWidgets import QPushButton

        img = PIL.Image.new("RGB", (6, 6), (40, 170, 90))
        buf = io.BytesIO()
        img.save(buf, format="PNG")
        art_bytes = buf.getvalue()

        page = self.window.disc_page
        self.assertIsNone(page.findChild(QPushButton, "playSelectedCdTracks"))
        self.assertIsNotNone(self.window.player_cd_panel)
        self.window.clear_queue()

        # Pre-existing completed ripped file on disk & in queue must survive eject untouched
        completed_rip = self.root / "01 - Saved Rip.wav"
        write_wav(completed_rip, 1024)
        self.window.audio_queue.add_files([completed_rip])

        page.drives.addItem("D:")
        self.window.refresh_player_cd_panel()
        load_cd_btn = self.window.player_cd_panel.findChild(QPushButton, "loadCdToQueue")
        eject_cd_btn = self.window.player_cd_panel.findChild(QPushButton, "ejectPlayerCd")
        self.assertIsNotNone(load_cd_btn)
        self.assertIsNotNone(eject_cd_btn)
        toc = {
            "device": "D:",
            "leadout_lba": 100,
            "tracks": [
                {"track": 1, "start_lba": 0, "sectors": 50, "duration": 50 / 75.0, "is_audio": True, "title": "Track 01"},
                {"track": 2, "start_lba": 50, "sectors": 50, "duration": 50 / 75.0, "is_audio": True, "title": "Track 02"},
            ],
        }
        online_meta = {
            "artist": "Initial Artist",
            "album": "Initial Album",
            "year": "2024",
            "source": "MusicBrainz",
            "art_bytes": art_bytes,
            "tracks": [{"title": "Auto One"}, {"title": "Auto Two"}],
        }

        # 1) Auto-load OFF + Auto-metadata ON: Ripper detects disc & fetches metadata/art, Player queue NOT modified, NO autoplay
        self.window.placeholder_toggles["cd_auto_load_var"].setChecked(False)
        self.window.cd_auto_metadata_checkbox.setChecked(True)
        with patch("media_pages.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "fetch_cd_metadata_and_art_full", return_value=online_meta):
            page.poll_disc()
            self.wait_jobs()

        self.assertIs(page.toc, toc)
        self.assertEqual(page.artist_entry.text(), "Initial Artist")
        self.assertEqual(page.table.item(0, 3).text(), "Auto One")
        self.assertEqual(self.window.audio_queue.paths, (completed_rip,))
        self.assertEqual(self.window.media.playback_state, "stopped")
        self.assertIn("Initial Album", self.window.player_cd_status.text())

        # Manual edit while NOT queued in Player must NOT add CD tracks to Player queue
        page.artist_entry.setText("Edited Unqueued Artist")
        page.artist_entry.editingFinished.emit()
        self.assertEqual(self.window.audio_queue.paths, (completed_rip,))

        # 2) Media Player "Load CD" loads disc into queue without autoplay
        with patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc):
            load_cd_btn.click()
            self.wait_jobs()
        self.assertEqual(len(self.window.audio_queue.paths), 3)
        self.assertEqual(self.window.media.playback_state, "stopped")
        self.assertEqual(self.window.audio_queue.paths[1].artist, "Edited Unqueued Artist")
        self.assertEqual(self.window.audio_queue.paths[1].title, "Auto One")

        # 3) Ripper manual release & inline track title edits propagate to queued same-disc tracks and block late auto results
        page.album_entry.setText("Corrected Album")
        page.album_entry.editingFinished.emit()
        page.year_entry.setText("2026")
        page.year_entry.editingFinished.emit()
        page.table.item(0, 3).setText("Corrected Track 1")
        self.assertEqual(self.window.audio_queue.paths[1].album, "Corrected Album")
        self.assertEqual(self.window.audio_queue.paths[1].year, "2026")
        self.assertEqual(self.window.audio_queue.paths[1].title, "Corrected Track 1")

        # 4) Eject immediately invalidates cached metadata/art & resets displayed info before worker completes,
        #    blocks stale async responses, and preserves completed ripped files
        eject_gate = threading.Event()
        eject_entered = threading.Event()

        def slow_eject(_dev):
            eject_entered.set()
            eject_gate.wait(timeout=5.0)
            return "tray opened"

        stale_epoch = page._disc_epoch
        with patch("media_pages.eject_disc", side_effect=slow_eject):
            eject_cd_btn.click()
            # Immediately synchronous invalidation before slow_eject finishes:
            self.assertIsNone(page.toc)
            self.assertIsNone(page.disc_meta_result)
            self.assertEqual(page.disc_artwork, b"")
            self.assertEqual(page.table.rowCount(), 0)
            self.assertEqual(self.window.audio_queue.paths, (completed_rip,))
            self.assertIn("No audio CD loaded", self.window.player_cd_status.text())
            self.assertGreater(page._disc_epoch, stale_epoch)
            eject_gate.set()
            self.wait_jobs()

        self.assertTrue(completed_rip.is_file())
        self.assertEqual(self.window.audio_queue.paths, (completed_rip,))


if __name__ == "__main__":
    unittest.main()
