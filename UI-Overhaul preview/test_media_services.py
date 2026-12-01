import os
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest
import wave
from pathlib import Path
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

from PySide6.QtCore import QCoreApplication
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication

from audio_queue import AudioQueue
from media_controller import MediaController
from media_services import Cancellation, OperationCancelled, classic_core, convert_folder, convert_track, decode_track, rip_tracks


def write_wav(path, frames=512):
    pcm = b"".join(struct.pack("<h", (index % 32 - 16) * 100) for index in range(frames))
    with wave.open(str(path), "wb") as audio:
        audio.setparams((1, 2, 44100, frames, "NONE", "not compressed"))
        audio.writeframes(pcm)
    return pcm


class ServiceTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.source = self.root / "Track.wav"
        self.pcm = write_wav(self.source)
        self.cancel = Cancellation()
        self.core = classic_core()

    def test_import_does_not_create_classic_gui_and_decode_preserves_pcm(self):
        self.assertIsNone(self.core.tk._default_root)
        meta, pcm = decode_track(self.source, self.cancel, lambda message: None)
        self.assertEqual(pcm, self.pcm)
        self.assertEqual((meta["channels"], meta["sample_width"], meta["sample_rate"]), (1, 2, 44100))
        self.cancel.cancel()
        with self.assertRaises(OperationCancelled):
            decode_track(self.source, self.cancel, lambda message: None)

    def test_real_v5_encoding_roundtrip_tags_and_existing_output_protection(self):
        output = self.root / "Track.7ZLAF"
        # Use the real codec with bounded worker count on developer machines.
        with patch.object(self.core.os, "cpu_count", return_value=2):
            convert_track(self.source, output, "Fast", self.cancel, lambda message: None,
                          {"title": "Migration test", "artist": "7ZLAF"})
        meta, pcm = self.core.decode_7zlaf(str(output))
        self.assertEqual(pcm, self.pcm)
        self.assertEqual(meta["tags"]["title"], "Migration test")
        self.assertEqual(meta["tags"]["artist"], "7ZLAF")
        original = output.read_bytes()
        with self.assertRaises(FileExistsError):
            convert_track(self.source, output, "Fast", self.cancel, lambda message: None)
        self.assertEqual(output.read_bytes(), original)
        self.assertFalse(any(self.root.glob(".7zlaf-*")))

    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux portable vendor bootstrap")
    def test_spawned_conversion_uses_preview_dependencies(self):
        output = self.root / "spawned.7ZLAF"
        probe = Path(__file__).with_name("spawn_conversion_probe.py")
        result = subprocess.run([sys.executable, str(probe), str(self.source), str(output)],
                                capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("spawn conversion verified", result.stdout)
        _, pcm = self.core.decode_7zlaf(str(output))
        self.assertEqual(pcm, self.pcm)

    def test_flac_decode_preserves_48000hz_stereo_24bit_metadata_and_art(self):
        import io
        import numpy as np
        source = self.root / "HighResolution.flac"
        samples = np.tile(np.array([[-8388608, 8388607], [12345, -54321]], dtype=np.int32), (256, 1))
        self.core.sf.write(str(source), samples << 8, 48000, subtype="PCM_24")
        art = io.BytesIO()
        self.core.Image.new("RGB", (8, 8), "red").save(art, format="PNG")
        self.core.write_tags_art_to_file(str(source), {"title": "<b>Literal title</b>", "artist": "Artist"}, art.getvalue())
        meta, pcm = decode_track(source, self.cancel, lambda message: None)
        self.assertEqual((meta["sample_rate"], meta["channels"], meta["sample_width"]), (48000, 2, 3))
        np.testing.assert_array_equal(self.core.pcm_to_int64(pcm, 3, 2), samples)
        self.assertEqual(meta["tags"]["title"], "<b>Literal title</b>")
        self.assertEqual(meta["art_bytes"], art.getvalue())

    def test_failed_verification_never_publishes_output(self):
        output = self.root / "bad.7ZLAF"
        with patch.object(self.core, "encode_audio_to_7zlaf_v5", return_value={"lossless_ok": False}):
            with self.assertRaisesRegex(RuntimeError, "verification failed"):
                convert_track(self.source, output, "Fast", self.cancel, lambda message: None)
        self.assertIsNone(self.core._DECODE_TLS.cancel_flag)
        self.assertFalse(output.exists())
        self.assertFalse(any(self.root.glob(".7zlaf-*")))

    def test_batch_preflight_collision_and_output_recursion_guards(self):
        output = self.root.parent / (self.root.name + "-output")
        with self.assertRaisesRegex(ValueError, "outside"):
            convert_folder(self.root, self.root / "output", "Fast", True, self.cancel, lambda message: None)
        (self.root / "Track.flac").touch()
        with self.assertRaisesRegex(ValueError, "duplicate"):
            convert_folder(self.root, output, "Fast", True, self.cancel, lambda message: None)
        self.assertFalse(output.exists())

    def test_batch_preserves_subfolders_skips_existing_and_honors_cancel(self):
        source, output = self.root / "input", self.root / "output"
        (source / "Album").mkdir(parents=True)
        write_wav(source / "Existing.wav")
        expected = write_wav(source / "Album" / "New.wav")
        output.mkdir()
        existing = output / "Existing.7ZLAF"
        existing.write_bytes(b"keep existing output")
        with patch.object(self.core.os, "cpu_count", return_value=2):
            result = convert_folder(source, output, "Fast", True, self.cancel, lambda message: None)
        self.assertIn("Converted 1 files; skipped 1", result)
        self.assertEqual(existing.read_bytes(), b"keep existing output")
        _, pcm = self.core.decode_7zlaf(str(output / "Album" / "New.7ZLAF"))
        self.assertEqual(pcm, expected)
        self.cancel.cancel()
        cancelled_output = self.root / "cancelled-output"
        with self.assertRaises(OperationCancelled):
            convert_folder(source, cancelled_output, "Fast", True, self.cancel, lambda message: None)
        self.assertFalse(cancelled_output.exists())

    def test_output_copy_failure_removes_partial_file_and_never_replaces_existing(self):
        from media_services import _publish
        output = self.root / "published.7ZLAF"
        def fail_copy(source, destination):
            destination.write(b"partial")
            raise OSError("simulated full output disk")
        with patch("media_services.shutil.copyfileobj", side_effect=fail_copy):
            with self.assertRaisesRegex(OSError, "full output disk"):
                _publish(self.source, output)
        self.assertFalse(output.exists())
        output.write_bytes(b"existing")
        with self.assertRaises(FileExistsError):
            _publish(self.source, output)
        self.assertEqual(output.read_bytes(), b"existing")

    def test_rip_refuses_incomplete_or_concealed_audio(self):
        toc = {"device": "test-device", "leadout_lba": 1}
        track = {"track": 1, "sectors": 1}
        output = self.root / "rips"

        def fake_rip(device, info, path, *args, **kwargs):
            write_wav(path, 587)
            return {}
        with patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip):
            with self.assertRaisesRegex(RuntimeError, "incomplete"):
                rip_tracks(toc, [track], output, self.cancel, lambda message: None)
        self.assertFalse((output / "Track 01.wav").exists())
        def concealed_rip(device, info, path, *args, **kwargs):
            write_wav(path, 588)
            return {"concealed_sectors": 1}
        with patch.object(self.core, "rip_cd_track_to_wav", side_effect=concealed_rip):
            with self.assertRaisesRegex(RuntimeError, "unresolved"):
                rip_tracks(toc, [track], output, self.cancel, lambda message: None)
        self.assertFalse((output / "Track 01.wav").exists())
        def complete_rip(device, info, path, *args, **kwargs):
            write_wav(path, 588)
            return {"crc32": "test-crc"}
        with patch.object(self.core, "rip_cd_track_to_wav", side_effect=complete_rip):
            result = rip_tracks(toc, [track], output, self.cancel, lambda message: None)
        self.assertIn("Ripped 1 tracks", result)
        self.assertTrue((output / "Track 01.wav").exists())

    def test_audio_engine_reports_output_failure_once(self):
        engine = self.core.AudioEngine()
        try:
            meta, pcm = decode_track(self.source, self.cancel, lambda message: None)
            with patch.object(engine, "_open_stream_internal", side_effect=RuntimeError("test output unavailable")):
                engine.load(meta, pcm, autoplay=True)
                deadline = time.monotonic() + 3
                error = ""
                while time.monotonic() < deadline and not error:
                    error = engine.consume_error()
                    time.sleep(0.01)
                self.assertIn("test output unavailable", error)
                self.assertFalse(engine.playing)
                self.assertEqual(engine.consume_error(), "")
        finally:
            engine.close_stream()
        self.assertFalse(engine._writer_thread.is_alive())


class ControllerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        self.queue = AudioQueue()
        self.controller = MediaController(self.queue)
        self.addCleanup(self.cleanup)

    def cleanup(self):
        self.controller.cancel_jobs()
        deadline = time.monotonic() + 5
        while self.controller.jobs and time.monotonic() < deadline:
            QTest.qWait(20)
        self.assertTrue(self.controller.shutdown())
        self.controller.deleteLater()
        self.app.processEvents()

    def wait_jobs(self):
        deadline = time.monotonic() + 5
        while self.controller.jobs and time.monotonic() < deadline:
            QTest.qWait(20)
        self.assertFalse(self.controller.jobs)

    def test_worker_error_is_reported_and_duplicate_job_is_rejected(self):
        errors, completed = [], []
        self.controller.error.connect(errors.append)
        gate = threading.Event()
        def operation(cancel, progress):
            gate.wait(2)
            raise ValueError("bad input")
        self.assertTrue(self.controller.run_job("Task", operation, completed.append))
        self.assertFalse(self.controller.run_job("Task", operation, completed.append))
        gate.set()
        self.wait_jobs()
        self.assertEqual(errors, ["bad input"])
        self.assertEqual(completed, [])

    def test_shutdown_cancels_worker_and_does_not_deliver_stale_success(self):
        completed = []
        def operation(cancel, progress):
            while not cancel.event.wait(0.01):
                pass
            return "stale"
        self.controller.run_job("Task", operation, completed.append)
        self.assertFalse(self.controller.shutdown())
        self.wait_jobs()
        self.assertEqual(completed, [])


if __name__ == "__main__":
    unittest.main()
