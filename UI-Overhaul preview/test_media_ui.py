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

    def test_auto_cd_lookup_runs_once_per_insertion_and_respects_disable(self):
        page = self.window.disc_page
        page.drives.addItem("test-device")
        tracks = [{"track": 1, "sectors": 1, "start_lba": 0, "duration": 1 / 75, "title": "Track 01"}]
        toc = {"device": "test-device", "leadout_lba": 1, "tracks": tracks}
        metadata = {"artist": "Artist", "album": "Album", "source": "Test", "tracks": [{"title": "Song"}]}
        with patch("media_pages.disc_presence", side_effect=["empty", "ready", "ready", "ready", "empty", "ready", "ready"]) as presence, \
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
            self.window.placeholder_toggles["cd_auto_load_var"].setChecked(False)
            page.poll_disc()
            self.wait_jobs()
            self.assertEqual(presence.call_count, 7)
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
        with patch.object(self.core, "fetch_cd_metadata_and_art_full", return_value=response) as lookup:
            page.lookup_metadata()
            self.wait_jobs()
        lookup.assert_called_once_with(tracks, 1)
        self.assertEqual(page.table.item(0, 3).text(), "Online title")
        self.assertIn("Artist - Album - 2026", page.disc_metadata.text())
        self.assertEqual(tracks[0]["title"], "Track 01")
        self.assertIn("not written", self.window.activity.text())
        with patch.object(self.core, "fetch_cd_metadata_and_art_full", return_value={"album": "Other", "tracks": []}):
            page.lookup_metadata()
            self.wait_jobs()
        self.assertIn("track count differs", self.window.activity.text())
        with patch.object(self.core, "fetch_cd_metadata_and_art_full", return_value=None):
            page.lookup_metadata()
            self.wait_jobs()
        self.assertIn("No CD metadata", self.errors[-1])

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
        self.assertIsNone(convert.call_args.kwargs["tags"])
        self.assertTrue(convert.call_args.kwargs["return_outputs"])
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
        self.assertIn(created, self.window.audio_queue.paths)
        self.assertEqual(self.window.media.playback_state, "stopped")
        before = self.window.audio_queue.paths
        with patch("media_pages.convert_folder", side_effect=RuntimeError("batch failed")):
            page.start.click()
            self.wait_jobs()
        self.assertEqual(self.window.audio_queue.paths, before)
        self.assertIn("batch failed", self.errors[-1])


if __name__ == "__main__":
    unittest.main()
