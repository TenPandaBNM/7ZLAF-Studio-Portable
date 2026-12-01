import os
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
        page.output.setText(str(self.root / "rips"))
        with patch("media_pages.rip_tracks", return_value="Ripped 1 track") as rip:
            page.rip()
            self.wait_jobs()
        rip.assert_called_once()
        self.assertEqual(rip.call_args.args[1], toc["tracks"])
        self.assertIn("Ripped 1 track", self.window.activity.text())

    def test_conversion_page_passes_profile_and_tag_overrides_to_worker(self):
        page = self.window.single_conversion
        page.source.setText(str(self.track))
        page.output.setText(str(self.root / "encoded.7ZLAF"))
        page.title_entry.setText("Custom title")
        with patch("media_pages.convert_track", return_value="encoded.7ZLAF") as convert:
            page.start.click()
            self.wait_jobs()
        self.assertEqual(convert.call_args.args[2], "Fast")
        self.assertEqual(convert.call_args.args[5]["title"], "Custom title")
        self.assertIn("Conversion complete", self.window.activity.text())


if __name__ == "__main__":
    unittest.main()
