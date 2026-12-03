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
from media_services import Cancellation, OperationCancelled, backend_core, classic_core, convert_folder, convert_track, decode_track, disc_presence, read_v5_metadata, rip_tracks, save_v5_metadata_copy


def write_wav(path, frames=512):
    pcm = b"".join(struct.pack("<h", (index % 32 - 16) * 100) for index in range(frames))
    with wave.open(str(path), "wb") as audio:
        audio.setparams((1, 2, 44100, frames, "NONE", "not compressed"))
        audio.writeframes(pcm)
    return pcm



def write_stereo_wav_bytes(path, pcm_bytes):
    assert len(pcm_bytes) % 4 == 0
    frames = len(pcm_bytes) // 4
    with wave.open(str(path), "wb") as audio:
        audio.setparams((2, 2, 44100, frames, "NONE", "not compressed"))
        audio.writeframes(pcm_bytes)


def build_ctdb_rs_fixture(core, track_sector_counts=(10, 10), npar=8, stride_samples=2940):
    """Build deterministic Red Book stereo tracks + canonical CUETools CTDB v3 GF(2^16) syndromes."""
    import array
    import base64
    import zlib
    import numpy as np

    gf = core.Galois16.get()
    track_pcms = []
    sample_idx = 0
    for t_idx, sectors in enumerate(track_sector_counts, 1):
        u16 = array.array("H")
        for _frame in range(sectors * 588):
            left = ((sample_idx * 73 + t_idx * 911) ^ 0x5A3C) & 0xFFFF
            right = ((sample_idx * 137 + t_idx * 353) ^ 0xA5C3) & 0xFFFF
            u16.append(left)
            u16.append(right)
            sample_idx += 1
        if sys.byteorder != "little":
            u16.byteswap()
        track_pcms.append(u16.tobytes())

    full_pcm = b"".join(track_pcms)
    total_samples = len(full_pcm) // 4
    pre_s = int(stride_samples)
    suf_s = int(stride_samples) + (total_samples % int(stride_samples))

    disc_crc = f"{zlib.crc32(full_pcm[pre_s * 4 : (total_samples - suf_s) * 4]) & 0xFFFFFFFF:08X}"
    track_crcs = []
    cur_sample = 0
    n_tracks = len(track_sector_counts)
    for idx, sectors in enumerate(track_sector_counts):
        t_samples = sectors * 588
        s_start = cur_sample + (pre_s if idx == 0 else 0)
        s_end = cur_sample + t_samples - (suf_s if idx == n_tracks - 1 else 0)
        track_crcs.append(f"{zlib.crc32(full_pcm[s_start * 4 : s_end * 4]) & 0xFFFFFFFF:08X}")
        cur_sample += t_samples

    lanes = int(stride_samples) * 2
    n_strides = (total_samples - pre_s - suf_s) // int(stride_samples)
    inner_u16 = np.frombuffer(full_pcm[pre_s * 4 : (total_samples - suf_s) * 4], dtype="<u2").reshape(n_strides, lanes)
    syn = core._ctdb_compute_lane_syndromes(inner_u16, npar, gf)
    parity_bytes = np.ascontiguousarray(syn, dtype="<u2").tobytes()
    syndrome_b64 = base64.b64encode(np.ascontiguousarray(syn[:, 0], dtype="<u2").tobytes()).decode("ascii")

    entry = {
        "id": "fixture-1",
        "crc32": disc_crc,
        "confidence": 42,
        "track_crcs": track_crcs,
        "has_parity": "https://db.cuetools.net/parity/fixture-1",
        "parity_url": "https://db.cuetools.net/parity/fixture-1",
        "parity_bytes_inline": b"",
        "npar": npar,
        "stride": stride_samples,
        "syndrome_b64": syndrome_b64,
    }
    return track_pcms, entry, parity_bytes


class ServiceTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        self.source = self.root / "Track.wav"
        self.pcm = write_wav(self.source)
        self.cancel = Cancellation()
        self.core = classic_core()

    @unittest.skipUnless(sys.platform == "win32", "Windows optical status")
    def test_windows_disc_presence_closes_handle_and_reports_status(self):
        from unittest.mock import Mock
        kernel = Mock()
        kernel.CreateFileW.return_value = 123
        with patch.object(self.core, "_win_kernel32", return_value=kernel), \
             patch.object(self.core, "_win_cd_close") as close, \
             patch("media_services.ctypes.get_last_error", return_value=1112):
            kernel.DeviceIoControl.return_value = 0
            self.assertEqual(disc_presence("D:"), "empty")
            self.assertEqual(kernel.CreateFileW.call_args.args[1], 0x80)
            self.assertEqual(kernel.DeviceIoControl.call_args.args[1], 0x002D0800)
            close.assert_called_once_with(123)
            kernel.DeviceIoControl.return_value = 1
            self.assertEqual(disc_presence("D:"), "ready")
        with patch.object(self.core, "_win_kernel32", return_value=kernel), \
             patch.object(self.core, "_win_cd_close"), \
             patch("media_services.ctypes.get_last_error", return_value=5):
            kernel.DeviceIoControl.return_value = 0
            with self.assertRaisesRegex(OSError, "Windows error 5"):
                disc_presence("D:")

    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux optical status")
    def test_linux_disc_presence_closes_fd_and_reports_status(self):
        with patch("media_services.os.open", return_value=123), patch("media_services.os.close") as close, \
             patch("fcntl.ioctl", side_effect=[2, 4, 3, 0]):
            self.assertEqual(disc_presence("/dev/test"), "empty")
            self.assertEqual(disc_presence("/dev/test"), "ready")
            self.assertEqual(disc_presence("/dev/test"), "pending")
            with self.assertRaisesRegex(OSError, "unknown media status 0"):
                disc_presence("/dev/test")
        self.assertEqual(close.call_count, 4)

    def test_import_does_not_create_classic_gui_and_decode_preserves_pcm(self):
        self.assertIs(backend_core(), self.core)
        self.assertFalse(hasattr(self.core, "tk"))
        self.assertFalse(hasattr(self.core, "SevenZLAFStudioApp"))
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

    @unittest.skipUnless(sys.platform == "win32", "Windows native decoder")
    def test_windows_native_v5_matches_python_and_reports_missing_library(self):
        self.assertIsNotNone(self.core._FAST_LIB, "Build windows/build_native_decoder.ps1 before running this test")
        output = self.root / "native.7ZLAF"
        with patch.object(self.core.os, "cpu_count", return_value=2):
            convert_track(self.source, output, "Fast", self.cancel, lambda message: None)
            native_meta, native_pcm = decode_track(output, self.cancel, lambda message: None)
            with patch.object(self.core, "_FAST_LIB", None):
                with self.assertRaisesRegex(RuntimeError, r"_7zlaf_fast\.dll"):
                    decode_track(output, self.cancel, lambda message: None)
                reference_meta, reference_pcm = self.core.decode_7zlaf(str(output))
        self.assertEqual(native_pcm, self.pcm)
        self.assertEqual(native_pcm, reference_pcm)
        for key in ("channels", "sample_width", "sample_rate", "num_frames"):
            self.assertEqual(native_meta[key], reference_meta[key])
        with patch.object(self.core._FAST_LIB, "fast_decode_v5_all", return_value=-10):
            with self.assertRaisesRegex(RuntimeError, r"Native v5 decoding failed \(code -10\)"):
                decode_track(output, self.cancel, lambda message: None)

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

    def test_single_and_batch_artwork_preference_preserves_pcm_and_tags(self):
        import io
        art = io.BytesIO()
        self.core.Image.new("RGB", (8, 8), "red").save(art, format="PNG")
        (self.root / "cover.png").write_bytes(art.getvalue())
        output_dir = tempfile.TemporaryDirectory()
        self.addCleanup(output_dir.cleanup)
        batch = Path(output_dir.name)
        with patch.object(self.core.os, "cpu_count", return_value=2):
            with_art = self.root / "with-art.7ZLAF"
            without_art = self.root / "without-art.7ZLAF"
            convert_track(self.source, with_art, "Fast", self.cancel, lambda message: None, {"title": "Test"})
            convert_track(self.source, without_art, "Fast", self.cancel, lambda message: None, {"title": "Test"}, embed_art=False)
            convert_folder(self.root, batch, "Fast", False, self.cancel, lambda message: None, embed_art=False,
                           tags={"artist": "Batch artist", "album": "Batch album", "year": "2026"})
        for path, expect_art in ((with_art, True), (without_art, False), (batch / "Track.7ZLAF", False)):
            meta, pcm = self.core.decode_7zlaf(str(path))
            self.assertEqual(pcm, self.pcm)
            self.assertEqual(self.core.peek_audio_info(str(path))["has_embedded_art"], expect_art)
            if expect_art:
                image = self.core.Image.open(io.BytesIO(meta["art_bytes"])).convert("RGB")
                self.assertEqual(image.size, (8, 8))
                self.assertEqual(image.getpixel((0, 0)), (255, 0, 0))
            if path != batch / "Track.7ZLAF":
                self.assertEqual(meta["tags"]["title"], "Test")
            else:
                self.assertEqual({key: meta["tags"][key] for key in ("artist", "album", "year")},
                                 {"artist": "Batch artist", "album": "Batch album", "year": "2026"})

    def test_metadata_copy_preserves_audio_and_source_and_rejects_overwrites(self):
        import io
        source = self.root / "original.7ZLAF"
        output = self.root / "edited.7ZLAF"
        image = self.root / "cover.png"
        self.core.Image.new("RGB", (5, 6), "blue").save(image, format="PNG")
        with patch.object(self.core.os, "cpu_count", return_value=2):
            convert_track(self.source, source, "Fast", self.cancel, lambda message: None, {"title": "Before"}, embed_art=False)
        original = source.read_bytes()
        save_v5_metadata_copy(source, output, {"title": "After", "artist": "Artist", "album": "", "year": "2026"},
                              True, str(image), False, True, self.cancel, lambda message: None)
        self.assertEqual(source.read_bytes(), original)
        tags, art = read_v5_metadata(output, self.cancel, lambda message: None)
        self.assertEqual((tags["title"], tags["artist"], tags["year"]), ("After", "Artist", "2026"))
        self.assertNotIn("album", tags)
        self.assertEqual(self.core.Image.open(io.BytesIO(art)).convert("RGB").getpixel((0, 0)), (0, 0, 255))
        _, pcm = self.core.decode_7zlaf(str(output))
        self.assertEqual(pcm, self.pcm)
        with self.assertRaises(FileExistsError):
            save_v5_metadata_copy(source, output, {}, True, "", False, True, self.cancel, lambda message: None)
        with self.assertRaisesRegex(ValueError, "source cannot be overwritten"):
            save_v5_metadata_copy(source, source, {}, True, "", False, True, self.cancel, lambda message: None)
        self.assertEqual(source.read_bytes(), original)
        bad_art = self.root / "bad.png"
        bad_art.write_bytes(b"not an image")
        bad_output = self.root / "invalid.7ZLAF"
        with self.assertRaises(OSError):
            save_v5_metadata_copy(source, bad_output, {}, True, str(bad_art), False, True, self.cancel, lambda message: None)
        self.assertFalse(bad_output.exists())

    def test_failed_verification_never_publishes_output(self):
        output = self.root / "bad.7ZLAF"
        with patch("media_services.encode_audio_to_7zlaf_v5_low_end", return_value={"lossless_ok": False}):
            with self.assertRaisesRegex(RuntimeError, "verification failed"):
                convert_track(self.source, output, "Fast", self.cancel, lambda message: None)
        self.assertIsNone(self.core._DECODE_TLS.cancel_flag)
        self.assertFalse(output.exists())
        self.assertFalse(any(self.root.glob(".7zlaf-*")))

        classic_bad = self.root / "bad_classic.7ZLAF"
        with patch.object(self.core, "encode_audio_to_7zlaf_v5", return_value={"lossless_ok": False}):
            with self.assertRaisesRegex(RuntimeError, "verification failed"):
                convert_track(
                    self.source,
                    classic_bad,
                    "Fast",
                    self.cancel,
                    lambda message: None,
                    encoder_backend="classic",
                )
        self.assertIsNone(self.core._DECODE_TLS.cancel_flag)
        self.assertFalse(classic_bad.exists())
        self.assertFalse(any(self.root.glob(".7zlaf-*")))

    def test_batch_online_lookup_matches_tags_and_embeds_art_without_changing_pcm(self):
        import io
        image = io.BytesIO()
        self.core.Image.new("RGB", (6, 5), "red").save(image, format="PNG")
        artwork = image.getvalue()
        metadata = {"title": "Song", "artist": "Artist", "album": "", "year": ""}
        match = {"title": "song", "artist": "artist", "album": "Album", "year": "2025", "art_urls": ["https://example.test/cover"]}
        destination = self.root / "online.7ZLAF"
        with patch.object(self.core, "extract_any_metadata_and_art", return_value=(metadata.copy(), b"", "")), \
             patch.object(self.core, "search_itunes_online", return_value=[match]) as search, \
             patch.object(self.core, "fetch_first_available_art", return_value=artwork) as fetch, \
             patch.object(self.core.os, "cpu_count", return_value=2):
            convert_track(self.source, destination, "Fast", self.cancel, lambda message: None, online_missing=True)
        search.assert_called_once_with("Artist Song", limit=12)
        fetch.assert_called_once_with(match["art_urls"])
        result, pcm = self.core.decode_7zlaf(str(destination))
        self.assertEqual(pcm, self.pcm)
        self.assertEqual({key: result["tags"][key] for key in metadata},
                         {"title": "Song", "artist": "Artist", "album": "Album", "year": "2025"})
        self.assertEqual(self.core.Image.open(io.BytesIO(result["art_bytes"])).convert("RGB").getpixel((0, 0)), (255, 0, 0))

    def test_batch_online_lookup_rejects_missing_or_ambiguous_evidence(self):
        metadata = {"title": "Song", "artist": "Artist", "album": "", "year": ""}
        match = {"title": "Song", "artist": "Artist", "album": "Album", "year": "2025", "art_urls": ["https://example.test/art"]}
        destination = self.root / "not-published.7ZLAF"
        cases = [([], "No exact online match"),
                 ([match, dict(match, album="Other")], "ambiguous"),
                 ([dict(match, artist="Other")], "No exact online match"),
                 ([dict(match, art_urls=[])], "did not provide")]
        for hits, message in cases:
            with self.subTest(message=message), \
                 patch.object(self.core, "extract_any_metadata_and_art", return_value=(metadata.copy(), b"", "")), \
                 patch.object(self.core, "search_itunes_online", return_value=hits):
                with self.assertRaisesRegex(RuntimeError, message):
                    convert_track(self.source, destination, "Fast", self.cancel, lambda message: None, online_missing=True)
                self.assertFalse(destination.exists())
        with patch.object(self.core, "extract_any_metadata_and_art", return_value=(dict(metadata, artist=""), b"", "")), \
             patch.object(self.core, "search_itunes_online") as search:
            with self.assertRaisesRegex(ValueError, "requires both"):
                convert_track(self.source, destination, "Fast", self.cancel, lambda message: None, online_missing=True)
            search.assert_not_called()
        with patch.object(self.core, "extract_any_metadata_and_art", return_value=(metadata.copy(), b"", "")), \
             patch.object(self.core, "search_itunes_online", return_value=[match]), \
             patch.object(self.core, "fetch_first_available_art", return_value=b""):
            with self.assertRaisesRegex(RuntimeError, "Artwork download failed"):
                convert_track(self.source, destination, "Fast", self.cancel, lambda message: None, online_missing=True)
        self.assertFalse(destination.exists())

    def test_online_lookup_skips_complete_and_disabled_tracks_and_reports_failures(self):
        metadata = {"title": "Song", "artist": "Artist", "album": "Album", "year": "2025"}
        incomplete = dict(metadata, year="")
        output = self.root / "output.7ZLAF"
        with patch.object(self.core, "extract_any_metadata_and_art", return_value=(metadata.copy(), b"", "")), \
             patch.object(self.core, "search_itunes_online") as search, \
             patch.object(self.core.os, "cpu_count", return_value=2):
            convert_track(self.source, output, "Fast", self.cancel, lambda message: None, embed_art=False, online_missing=True)
            search.assert_not_called()
        disabled = self.root / "disabled.7ZLAF"
        with patch.object(self.core, "extract_any_metadata_and_art", return_value=(incomplete.copy(), b"", "")), \
             patch.object(self.core, "search_itunes_online") as search, \
             patch.object(self.core.os, "cpu_count", return_value=2):
            convert_track(self.source, disabled, "Fast", self.cancel, lambda message: None, embed_art=False)
            search.assert_not_called()
        failed = self.root / "failed.7ZLAF"
        with patch.object(self.core, "extract_any_metadata_and_art", return_value=(incomplete.copy(), b"", "")), \
             patch.object(self.core, "search_itunes_online", side_effect=OSError("network unavailable")):
            with self.assertRaisesRegex(OSError, "network unavailable"):
                convert_track(self.source, failed, "Fast", self.cancel, lambda message: None, embed_art=False, online_missing=True)
        self.assertFalse(failed.exists())
        def cancel_lookup(*args, **kwargs):
            self.cancel.cancel()
            return []
        with patch.object(self.core, "extract_any_metadata_and_art", return_value=(incomplete.copy(), b"", "")), \
             patch.object(self.core, "search_itunes_online", side_effect=cancel_lookup):
            with self.assertRaises(OperationCancelled):
                convert_track(self.source, failed, "Fast", self.cancel, lambda message: None, embed_art=False, online_missing=True)
        self.assertFalse(failed.exists())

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
            result, completed = convert_folder(source, output, "Fast", True, self.cancel, lambda message: None, return_outputs=True)
        self.assertIn("Converted 1 files; skipped 1", result)
        self.assertEqual(completed, [str(output / "Album" / "New.7ZLAF")])
        self.assertEqual(existing.read_bytes(), b"keep existing output")
        _, pcm = self.core.decode_7zlaf(str(output / "Album" / "New.7ZLAF"))
        self.assertEqual(pcm, expected)
        self.cancel.cancel()
        cancelled_output = self.root / "cancelled-output"
        with self.assertRaises(OperationCancelled):
            convert_folder(source, cancelled_output, "Fast", True, self.cancel, lambda message: None)
        self.assertFalse(cancelled_output.exists())

    def test_batch_and_rip_tracks_complete_each_item_before_the_next(self):
        source, output = self.root / "input", self.root / "output"
        source.mkdir()
        write_wav(source / "A.wav")
        write_wav(source / "B.wav")
        batch_order = []
        def fake_convert(path, destination, *args, **kwargs):
            batch_order.append(Path(path).name)
            if len(batch_order) == 2:
                self.assertEqual(batch_order, ["A.wav", "B.wav"])
            return str(destination)
        with patch("media_services.convert_track", side_effect=fake_convert):
            summary, outputs = convert_folder(source, output, "Fast", False, self.cancel, lambda message: None, return_outputs=True)
        self.assertEqual(batch_order, ["A.wav", "B.wav"])
        self.assertEqual(len(outputs), 2)
        self.assertIn("Converted 2 files", summary)

        tracks = [{"track": 1, "sectors": 1}, {"track": 2, "sectors": 1}]
        rip_order = []
        rip_output = self.root / "rips"
        def fake_rip(device, track, path, *args, **kwargs):
            rip_order.append(track["track"])
            if track["track"] == 2:
                self.assertTrue((rip_output / "Track 01.wav").is_file())
            write_wav(path, 588)
            return {"crc32": "test"}
        with patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip):
            rip_tracks({"device": "test-device", "leadout_lba": 2}, tracks, rip_output, self.cancel, lambda message: None)
        self.assertEqual(rip_order, [1, 2])
        self.assertTrue((rip_output / "Track 02.wav").is_file())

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

    def test_wav_artwork_preserves_audio_and_rejects_bad_art_or_disc_swap(self):
        import io
        from mutagen.wave import WAVE
        image = io.BytesIO()
        self.core.Image.new("RGB", (6, 5), "red").save(image, format="PNG")
        artwork = image.getvalue()
        track = {"track": 1, "sectors": 1, "start_lba": 0}
        toc = {"device": "test-device", "leadout_lba": 1, "tracks": [track]}
        replacement = {"device": "test-device", "leadout_lba": 2, "tracks": [track]}
        expected_pcm = b""
        def fake_rip(device, info, path, *args, **kwargs):
            nonlocal expected_pcm
            expected_pcm = write_wav(path, 588)
            return {"crc32": "test"}
        output = self.root / "art-rips"
        with patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip):
            rip_tracks(toc, [track], output, self.cancel, lambda message: None, artwork=artwork)
        result = output / "Track 01.wav"
        with wave.open(str(result), "rb") as audio:
            self.assertEqual(audio.readframes(588), expected_pcm)
        cover = WAVE(str(result)).tags.getall("APIC")
        self.assertEqual(len(cover), 1)
        self.assertEqual(cover[0].data, artwork)
        self.assertEqual(cover[0].mime, "image/png")
        metadata, decoded_pcm = decode_track(result, self.cancel, lambda message: None)
        self.assertEqual(decoded_pcm, expected_pcm)
        self.assertEqual(metadata["art_bytes"], artwork)
        invalid = self.root / "invalid-rips"
        with patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip):
            with self.assertRaises(OSError):
                rip_tracks(toc, [track], invalid, self.cancel, lambda message: None, artwork=b"invalid")
        self.assertFalse((invalid / "Track 01.wav").exists())
        changed_audio = self.root / "changed-audio-rips"
        with patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip), \
             patch("media_services._wav_audio_identity", side_effect=[("before", b"1"), ("after", b"2")]):
            with self.assertRaisesRegex(RuntimeError, "audio changed"):
                rip_tracks(toc, [track], changed_audio, self.cancel, lambda message: None, artwork=artwork)
        self.assertFalse((changed_audio / "Track 01.wav").exists())
        swapped = self.root / "swapped-rips"
        with patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", side_effect=[toc, replacement]), \
             patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip):
            with self.assertRaisesRegex(RuntimeError, "disc changed"):
                rip_tracks(toc, [track], swapped, self.cancel, lambda message: None, artwork=artwork)
        self.assertFalse((swapped / "Track 01.wav").exists())

    def test_c2_probe_failure_never_rips_and_supported_configuration_is_used(self):
        toc = {"device": "test-device", "leadout_lba": 1}
        track = {"track": 1, "sectors": 1, "start_lba": 0}
        output = self.root / "c2-rips"
        with patch("media_services.sys.platform", "linux"), \
             patch.object(self.core, "probe_drive_c2_support", return_value={"supported": False, "detail": "not supported"}), \
             patch.object(self.core, "rip_cd_track_to_wav") as rip:
            with self.assertRaisesRegex(RuntimeError, "C2 pointer reads unavailable"):
                rip_tracks(toc, [track], output, self.cancel, lambda message: None, use_c2=True)
            rip.assert_not_called()
            self.assertFalse(output.exists())
        config = {"supported": True, "detail": "test C2"}
        def complete_rip(device, info, path, *args, **kwargs):
            write_wav(path, 588)
            return {"crc32": "12345678"}
        with patch("media_services.sys.platform", "linux"), \
             patch.object(self.core, "probe_drive_c2_support", return_value=config), \
             patch.object(self.core, "rip_cd_track_to_wav", side_effect=complete_rip) as rip:
            rip_tracks(toc, [track], output, self.cancel, lambda message: None, use_c2=True, save_log=True)
        self.assertEqual(rip.call_args.kwargs["c2_cfg"], config)
        self.assertIn("C2: test C2", (output / "rip_log.txt").read_text(encoding="utf-8"))

    def test_rip_log_records_success_and_never_overwrites(self):
        toc = {"device": "test-device", "leadout_lba": 1}
        track = {"track": 1, "sectors": 1}
        output = self.root / "rips"
        def complete_rip(device, info, path, *args, **kwargs):
            write_wav(path, 588)
            return {"crc32": "12345678", "engine": "test engine", "retries": 2}
        with patch.object(self.core, "rip_cd_track_to_wav", side_effect=complete_rip) as rip:
            rip_tracks(toc, [track], output, self.cancel, lambda message: None, save_log=True)
            log = (output / "rip_log.txt").read_text(encoding="utf-8")
            self.assertIn("CRC32 12345678", log)
            self.assertIn("CTDB verification not performed", log)
            with self.assertRaisesRegex(FileExistsError, "Rip log already exists"):
                rip_tracks(toc, [track], output, self.cancel, lambda message: None, save_log=True)
            self.assertEqual(rip.call_count, 1)
            self.assertEqual((output / "rip_log.txt").read_text(encoding="utf-8"), log)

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



    def test_musicbrainz_rate_limiter_user_agent_retry_after_and_503(self):
        import concurrent.futures
        import email.utils
        import io
        import json
        import subprocess
        import threading
        import urllib.error

        expected_ua = "7ZLAF-Studio/0.0.6.0-rc1 ( https://github.com/TenPandaBNM/7ZLAF-Studio-Portable )"
        self.assertEqual(self.core.MUSICBRAINZ_USER_AGENT, expected_ua)
        self.assertEqual(self.core.USER_AGENT, expected_ua)
        self.assertEqual(self.core._Z7_USER_AGENT, expected_ua)
        self.assertEqual(self.core._Z7_CLEAN_UA, expected_ua)
        for bad_token in ("headphones", "python-musicbrainz", "python-urllib", "anonymous"):
            self.assertNotIn(bad_token, expected_ua.lower())

        # Pure local SHA-1 discid computation (never sleeps or touches network) + read_cd_toc "track" dict compatibility
        tracks = [{"track": 1, "start_lba": 150, "sectors": 15000}]
        with patch.object(self.core, "_Z7_ORIG_URLOPEN", side_effect=AssertionError("unexpected network")), \
             patch("time.sleep", side_effect=AssertionError("unexpected sleep")):
            discid = self.core.compute_musicbrainz_discid(tracks, 15150)
            v536_discid = self.core._z7_v536_compute_mb_discid(tracks, 15150)
        self.assertEqual(len(discid), 28)
        self.assertEqual(discid, v536_discid[0])

        # Shared monotonic slot scheduler across concurrent threads (reserves distinct >=1.1s slots)
        slot_lock = threading.Lock()
        clock = [200.0]
        reserved_waits = []

        def fake_monotonic():
            with slot_lock:
                return clock[0]

        def fake_sleep(dt):
            with slot_lock:
                reserved_waits.append(round(dt, 4))

        with patch.object(self.core.time, "monotonic", side_effect=fake_monotonic), \
             patch.object(self.core.time, "sleep", side_effect=fake_sleep):
            self.core._MB_NEXT_ALLOWED_T = 0.0
            with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
                futs = [
                    pool.submit(self.core._mb_rate_limit if i % 2 == 0 else self.core._z7_mb_pace, 1.1)
                    for i in range(4)
                ]
                for f in futs:
                    f.result()
        self.assertEqual(sorted(reserved_waits), [1.1, 2.2, 3.3])

        # Retry-After supports both numeric seconds (>4s without clamping) and HTTP-date
        self.assertAlmostEqual(self.core._parse_retry_after_seconds({"Retry-After": "11"}), 11.0, places=2)
        future_http_date = email.utils.formatdate(time.time() + 15.0, usegmt=True)
        parsed_date_wait = self.core._parse_retry_after_seconds({"Retry-After": future_http_date})
        self.assertIsNotNone(parsed_date_wait)
        self.assertGreater(parsed_date_wait, 8.0)
        self.assertLessEqual(parsed_date_wait, 20.0)

        # Verify actual request headers across ALL MusicBrainz & CAA request paths
        captured_headers = []

        class _OkJsonResp:
            headers = {}

            def __init__(self, body: bytes):
                self._buf = io.BytesIO(body)

            def read(self, n=-1):
                return self._buf.read(n)

            def __enter__(self):
                return self

            def __exit__(self, *args):
                return False

        def ok_open(req, timeout=10):
            hdrs = {k.lower(): v for k, v in req.header_items()}
            captured_headers.append((req.full_url, hdrs))
            if "coverartarchive.org" in req.full_url:
                return _OkJsonResp(b"\xff\xd8\xff\xe0" + b"JFIF" + (b"\x00" * 512))
            payload = {
                "releases": [
                    {
                        "id": "rel-1",
                        "title": "Test Album",
                        "date": "2024-01-01",
                        "artist-credit": [{"name": "Test Artist"}],
                        "media": [{"format": "CD", "tracks": [{"number": "1", "title": "Song 1"}]}],
                    }
                ],
                "recordings": [],
            }
            return _OkJsonResp(json.dumps(payload).encode("utf-8"))

        self.core._MB_NEXT_ALLOWED_T = 0.0
        with patch.object(self.core, "_Z7_ORIG_URLOPEN", side_effect=ok_open), \
             patch.object(self.core.time, "sleep"):
            cd_res = self.core.fetch_cd_metadata_and_art_full(tracks, 15150)
            self.core.search_musicbrainz_online("Test Artist Song 1")
            self.core.lookup_cd_by_discid(discid, 1)
            self.core.http_get_bytes(
                "https://musicbrainz.org/ws/2/discid/" + discid + "?fmt=json",
                allowed_hosts=("musicbrainz.org",),
                require_https=True,
            )
        self.assertEqual(cd_res["artist"], "Test Artist")
        self.assertGreaterEqual(len(captured_headers), 5)
        for url, hdrs in captured_headers:
            self.assertEqual(hdrs.get("user-agent"), expected_ua, msg=f"Wrong UA for {url}")
            self.assertNotIn("authorization", hdrs)

        # Verify spawned worker subprocess inherits the exact MUSICBRAINZ_USER_AGENT and _z7_urlopen wrapper
        preview_dir = str(Path(__file__).resolve().parent)
        proc = subprocess.run(
            [
                sys.executable,
                "-c",
                (
                    f"import sys; sys.path.insert(0, {preview_dir!r}); "
                    "import media_services as ms; c = ms.classic_core(); "
                    "print(c.MUSICBRAINZ_USER_AGENT); "
                    "print(c.urllib.request.urlopen is c._z7_urlopen)"
                ),
            ],
            capture_output=True,
            text=True,
            check=True,
            timeout=20,
        )
        lines = [ln.strip() for ln in proc.stdout.strip().splitlines() if ln.strip()]
        self.assertEqual(lines[-2], expected_ua)
        self.assertEqual(lines[-1], "True")

        # Verify HTTP 503 Retry-After handling & clear MusicBrainzRateLimitError
        seen_503 = []

        def throttled_open(req, timeout=10):
            seen_503.append(req)
            fp = io.BytesIO(b"rate limited")
            err = urllib.error.HTTPError(req.full_url, 503, "Service Unavailable", {"Retry-After": "9"}, fp)
            self.addCleanup(err.close)
            raise err

        self.core._MB_NEXT_ALLOWED_T = 0.0
        with patch.object(self.core, "_Z7_ORIG_URLOPEN", side_effect=throttled_open), \
             patch.object(self.core.time, "sleep"):
            with self.assertRaises(self.core.MusicBrainzRateLimitError) as ctx:
                self.core._musicbrainz_cd_lookup_direct(tracks, 15150)
        self.assertEqual(len(seen_503), 2)
        req_headers = {k.lower(): v for k, v in seen_503[0].header_items()}
        self.assertEqual(req_headers.get("user-agent"), expected_ua)
        self.assertNotIn("authorization", req_headers)
        self.assertIn("HTTP 503", str(ctx.exception))
        self.assertIn("9s", str(ctx.exception))

        # Full CD lookup surfaces MusicBrainzRateLimitError if fallbacks also miss, but succeeds if fallback matches
        with patch.object(self.core, "_musicbrainz_cd_lookup_direct", side_effect=self.core.MusicBrainzRateLimitError("MB 503 test")), \
             patch.object(self.core, "_ctdb_xml_metadata_fallback", return_value=None), \
             patch.object(self.core, "_gnudb_cddb_metadata_fallback", return_value=None):
            with self.assertRaisesRegex(self.core.MusicBrainzRateLimitError, "MB 503 test"):
                self.core.fetch_cd_metadata_and_art_full(tracks, 15150)

        fallback_hit = {"artist": "Fallback", "album": "Album", "year": "2025", "tracks": [{"track": 1, "title": "Hit"}], "source": "CTDB"}
        with patch.object(self.core, "_musicbrainz_cd_lookup_direct", side_effect=self.core.MusicBrainzRateLimitError("MB 503 test")), \
             patch.object(self.core, "_ctdb_xml_metadata_fallback", return_value=fallback_hit), \
             patch.object(self.core, "_fetch_online_cover_resilient", return_value=(b"", "")):
            recovered = self.core.fetch_cd_metadata_and_art_full(tracks, 15150)
        self.assertEqual(recovered["artist"], "Fallback")

    def test_url_validation_enhanced_cd_toc_and_ctdb_xml_hardening(self):
        # Scheme & host allowlist checks
        with self.assertRaisesRegex(ValueError, "Unsupported URL scheme"):
            self.core.http_get_bytes("file:///etc/passwd")
        with self.assertRaisesRegex(ValueError, "Blocked unexpected host"):
            self.core.http_get_bytes("https://evil.example.com/parity", allowed_hosts=("db.cuetools.net",))

        # Redirect handler blocks cross-host or scheme-downgrade redirects
        handler = self.core._RestrictedRedirectHandler(("db.cuetools.net",))
        req = self.core.urllib.request.Request("https://db.cuetools.net/lookup2.php")
        with self.assertRaisesRegex(ValueError, "Blocked unexpected host"):
            handler.redirect_request(req, None, 302, "Found", {}, "https://attacker.invalid/pwn")
        with self.assertRaisesRegex(ValueError, "Unsupported URL scheme"):
            handler.redirect_request(req, None, 302, "Found", {}, "file:///C:/Windows/win.ini")

        # Oversized HTTP body rejected by max_bytes
        class FakeResp:
            headers = {}

            def read(self, n):
                return b"x" * n

            def __enter__(self):
                return self

            def __exit__(self, *args):
                return False

        class FakeOpener:
            def open(self, req, timeout=10):
                return FakeResp()

        with patch.object(self.core.urllib.request, "build_opener", return_value=FakeOpener()):
            with self.assertRaisesRegex(ValueError, "exceeded maximum"):
                self.core.http_get_bytes("https://db.cuetools.net/parity/1", max_bytes=1024, allowed_hosts=("db.cuetools.net",))

        # query_ctdb input & XML entity / parity URL hardening
        with self.assertRaisesRegex(ValueError, "Invalid CTDB TOC"):
            self.core.query_ctdb("150:bad_toc")

        xxe_xml = b'<?xml version="1.0"?><!DOCTYPE ctdb [<!ENTITY xxe SYSTEM "file:///etc/passwd">]><ctdb/>'
        with patch.object(self.core, "http_get_bytes", return_value=xxe_xml):
            with self.assertRaisesRegex(ValueError, "DTD/entity"):
                self.core.query_ctdb("150:15150")

        evil_parity_xml = (
            b'<ctdb><entry id="1" crc32="12345678" confidence="5" trackcrcs="12345678" '
            b'hasparity="http://evil.example.com/parity.bin" npar="8" stride="2940"/></ctdb>'
        )
        with patch.object(self.core, "http_get_bytes", return_value=evil_parity_xml):
            parsed = self.core.query_ctdb("150:15150")
        self.assertEqual(parsed["entries"][0]["has_parity"], "")

    def test_ctdb_real_gf16_reed_solomon_verify_and_repair_with_pregap_and_offset(self):
        # Subcase A: Uncalibrated drive (+12 hardware offset -> detected_offset = -12) with pregap LBA 150
        # AND damage in BOTH tracks so offset discovery relies on syndrome_b64 (CUETools FindOffset)!
        track_pcms, entry, parity_bytes = build_ctdb_rs_fixture(self.core, (10, 10), npar=8, stride_samples=2940)
        ctdb_data = {"entries": [entry], "total_confidence": 42}

        drive_offset = 12
        full_clean = b"".join(track_pcms)
        shifted_full = full_clean[drive_offset * 4 :] + (b"\x00" * (drive_offset * 4))
        t1_bytes = len(track_pcms[0])
        shifted_t1 = bytearray(shifted_full[:t1_bytes])
        shifted_t2 = bytearray(shifted_full[t1_bytes:])

        clean_dir = self.root / "ctdb-clean-shifted"
        clean_dir.mkdir()
        w1, w2 = clean_dir / "t1.wav", clean_dir / "t2.wav"
        write_stereo_wav_bytes(w1, bytes(shifted_t1))
        write_stereo_wav_bytes(w2, bytes(shifted_t2))
        ver_clean = self.core.ctdb_verify_disc([str(w1), str(w2)], ctdb_data)
        self.assertTrue(ver_clean["verified"])
        self.assertEqual(ver_clean["offset"], -drive_offset)

        # Corrupt physical LBA 158 (Track 1 sector 8) AND physical LBA 162 (Track 2 sector 2)!
        # Note: lane 0 falls on every 5th sector; LBA 158 (sec 8) + LBA 162 (sec 12) leaves lane 0 with 0 errors
        # while corrupting ALL 2352 bytes of LBA 158 & LBA 162 so BOTH track CRCs fail!
        bad_lba_t1 = 158
        corrupted_t1 = bytearray(shifted_t1)
        for idx in range(8 * 2352, 9 * 2352):
            corrupted_t1[idx] ^= 0xA7
        bad_lba_t2 = 162
        corrupted_t2 = bytearray(shifted_t2)
        for idx in range(2 * 2352, 3 * 2352):
            corrupted_t2[idx] ^= 0x5C

        tracks_a = [
            {"track": 1, "start_lba": 150, "sectors": 10},
            {"track": 2, "start_lba": 160, "sectors": 10},
        ]
        toc_a = {"device": "mock-cd", "leadout_lba": 170, "ctdb_toc": "150:160:170", "tracks": tracks_a}
        out_a = self.root / "ctdb-repaired-uncalibrated"

        def fake_rip_uncal(device, track_info, wav_out, *args, **kwargs):
            self.assertEqual(kwargs.get("read_offset"), 0)
            if int(track_info["track"]) == 1:
                write_stereo_wav_bytes(wav_out, bytes(corrupted_t1))
                return {"crc32": "deadbeef", "engine": "mock", "retries": 3, "bad_lbas": [bad_lba_t1], "c2_unresolved": 1}
            write_stereo_wav_bytes(wav_out, bytes(corrupted_t2))
            return {"crc32": "cafebabe", "engine": "mock", "retries": 2, "bad_lbas": [bad_lba_t2], "c2_unresolved": 1}

        with patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip_uncal), \
             patch.object(self.core, "query_ctdb", return_value=ctdb_data), \
             patch.object(self.core, "http_get_bytes", return_value=parity_bytes):
            summary_a = rip_tracks(
                toc_a,
                tracks_a,
                out_a,
                self.cancel,
                lambda _msg: None,
                save_log=True,
                use_ctdb=True,
                read_offset=0,
            )

        self.assertIn("CTDB Repaired & Verified", summary_a)
        with wave.open(str(out_a / "Track 01.wav"), "rb") as wf1, wave.open(str(out_a / "Track 02.wav"), "rb") as wf2:
            self.assertEqual(wf1.readframes(10 * 588), bytes(shifted_t1))
            self.assertEqual(wf2.readframes(10 * 588), bytes(shifted_t2))
        log_a = (out_a / "rip_log.txt").read_text(encoding="utf-8")
        self.assertIn("Configured read offset: +0 samples", log_a)
        self.assertIn("Detected CTDB offset relative to rip: -12 samples", log_a)

        # Subcase B: Calibrated drive (read_offset = +12 -> detected_offset = 0) AND non-divisible disc length
        # (11 + 12 = 23 sectors -> laststride = 2940 + 3*588 = 4704 samples != stride)!
        pcms_b, entry_b, parity_b = build_ctdb_rs_fixture(self.core, (11, 12), npar=8, stride_samples=2940)
        ctdb_b = {"entries": [entry_b], "total_confidence": 19}
        cal_bad_lba = 158
        cal_bad_start = (cal_bad_lba - 150) * 2352 - drive_offset * 4
        cal_bad_end = cal_bad_start + 2352
        cal_corrupt_t1 = bytearray(pcms_b[0])
        for idx in range(cal_bad_start, cal_bad_end):
            cal_corrupt_t1[idx] ^= 0x3D

        tracks_b = [
            {"track": 1, "start_lba": 150, "sectors": 11},
            {"track": 2, "start_lba": 161, "sectors": 12},
        ]
        toc_b = {"device": "mock-cd", "leadout_lba": 173, "ctdb_toc": "150:161:173", "tracks": tracks_b}
        out_b = self.root / "ctdb-repaired-calibrated"

        def fake_rip_cal(device, track_info, wav_out, *args, **kwargs):
            self.assertEqual(kwargs.get("read_offset"), drive_offset)
            if int(track_info["track"]) == 1:
                write_stereo_wav_bytes(wav_out, bytes(cal_corrupt_t1))
                return {"crc32": "dead1111", "engine": "mock", "retries": 4, "bad_lbas": [cal_bad_lba], "c2_unresolved": 1}
            write_stereo_wav_bytes(wav_out, pcms_b[1])
            return {"crc32": "good2222", "engine": "mock", "retries": 0, "bad_lbas": []}

        with patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip_cal), \
             patch.object(self.core, "query_ctdb", return_value=ctdb_b), \
             patch.object(self.core, "http_get_bytes", return_value=parity_b):
            summary_b = rip_tracks(
                toc_b,
                tracks_b,
                out_b,
                self.cancel,
                lambda _msg: None,
                save_log=True,
                use_ctdb=True,
                read_offset=drive_offset,
            )

        self.assertIn("CTDB Repaired & Verified", summary_b)
        with wave.open(str(out_b / "Track 01.wav"), "rb") as wf1, wave.open(str(out_b / "Track 02.wav"), "rb") as wf2:
            self.assertEqual(wf1.readframes(11 * 588), pcms_b[0])
            self.assertEqual(wf2.readframes(12 * 588), pcms_b[1])
        log_b = (out_b / "rip_log.txt").read_text(encoding="utf-8")
        self.assertIn("Configured read offset: +12 samples", log_b)
        self.assertIn("Detected CTDB offset relative to rip: +0 samples", log_b)

    def test_ctdb_proof_gate_trim_errors_partial_selection_and_cancellation_never_publish(self):
        track_pcms, entry, parity_bytes = build_ctdb_rs_fixture(self.core, (10, 10), npar=8, stride_samples=2940)
        tracks = [
            {"track": 1, "start_lba": 150, "sectors": 10},
            {"track": 2, "start_lba": 160, "sectors": 10},
        ]
        toc = {"device": "mock-cd", "leadout_lba": 170, "ctdb_toc": "150:160:170", "tracks": tracks}

        # 1. Partial track selection is rejected up front before ripping or network
        partial_out = self.root / "partial-ctdb"
        with patch.object(self.core, "rip_cd_track_to_wav") as rip_mock:
            with self.assertRaisesRegex(ValueError, "all audio tracks"):
                rip_tracks(toc, [tracks[0]], partial_out, self.cancel, lambda _m: None, use_ctdb=True)
            rip_mock.assert_not_called()

        # 2. Bad sector in outer 5-sector lead-in trim (LBA 151) is rejected even though trimmed CRC32 matches!
        trim_out = self.root / "trim-bad-ctdb"
        leadin_corrupt_t1 = bytearray(track_pcms[0])
        leadin_corrupt_t1[600 * 4] ^= 0xFF

        def leadin_bad_rip(device, track_info, wav_out, *args, **kwargs):
            if int(track_info["track"]) == 1:
                write_stereo_wav_bytes(wav_out, bytes(leadin_corrupt_t1))
                return {"crc32": "11111111", "bad_lbas": [151], "concealed_sectors": 1}
            write_stereo_wav_bytes(wav_out, track_pcms[1])
            return {"crc32": "22222222", "bad_lbas": []}

        with patch.object(self.core, "rip_cd_track_to_wav", side_effect=leadin_bad_rip), \
             patch.object(self.core, "query_ctdb", return_value={"entries": [entry], "total_confidence": 42}):
            with self.assertRaisesRegex(RuntimeError, "outer lead-in/lead-out trim"):
                rip_tracks(toc, tracks, trim_out, self.cancel, lambda _m: None, use_ctdb=True)
        self.assertEqual(list(trim_out.glob("*.wav")), [])

        # 3. Weak proof gate test: matching whole-disc CRC32 with tampered per-track CRC must NOT verify or publish
        bad_tcrc0 = f"{(int(entry['track_crcs'][0], 16) ^ 1) & 0xFFFFFFFF:08X}"
        tampered_entry = dict(entry, track_crcs=[bad_tcrc0, entry["track_crcs"][1]])
        corrupt_mid_t1 = bytearray(track_pcms[0])
        for idx in range(7 * 588 * 4, 8 * 588 * 4):
            corrupt_mid_t1[idx] ^= 0x55
        proof_out = self.root / "proof-gate-ctdb"

        def mid_bad_rip(device, track_info, wav_out, *args, **kwargs):
            if int(track_info["track"]) == 1:
                write_stereo_wav_bytes(wav_out, bytes(corrupt_mid_t1))
                return {"crc32": "11111111", "bad_lbas": [157]}
            write_stereo_wav_bytes(wav_out, track_pcms[1])
            return {"crc32": "22222222", "bad_lbas": []}

        with patch.object(self.core, "rip_cd_track_to_wav", side_effect=mid_bad_rip), \
             patch.object(self.core, "query_ctdb", return_value={"entries": [tampered_entry], "total_confidence": 42}), \
             patch.object(self.core, "http_get_bytes", return_value=parity_bytes):
            with self.assertRaisesRegex(RuntimeError, "could not independently verify"):
                rip_tracks(toc, tracks, proof_out, self.cancel, lambda _m: None, use_ctdb=True)
        self.assertEqual(list(proof_out.glob("*.wav")), [])

        # 4. Cancellation during repair raises OperationCancelled and never publishes partial/corrupt files
        cancel_out = self.root / "cancel-ctdb"
        local_cancel = Cancellation()

        def cancel_on_parity(*args, **kwargs):
            local_cancel.cancel()
            return parity_bytes

        with patch.object(self.core, "rip_cd_track_to_wav", side_effect=mid_bad_rip), \
             patch.object(self.core, "query_ctdb", return_value={"entries": [entry], "total_confidence": 42}), \
             patch.object(self.core, "http_get_bytes", side_effect=cancel_on_parity):
            with self.assertRaises(OperationCancelled):
                rip_tracks(toc, tracks, cancel_out, local_cancel, lambda _m: None, use_ctdb=True)
        self.assertEqual(list(cancel_out.glob("*.wav")), [])

    @unittest.skipUnless(sys.platform == "win32", "Win32 IOCTL_SCSI_PASS_THROUGH_DIRECT C2 tests")
    def test_win32_sptd_c2_structures_sense_privilege_and_short_transfer(self):
        import ctypes
        from unittest.mock import Mock

        # Verify ABI structure size and alignment on 64-bit / 32-bit Windows
        expected_sptd_size = 56 if ctypes.sizeof(ctypes.c_void_p) == 8 else 44
        self.assertEqual(ctypes.sizeof(self.core._WinScsiPassThroughDirect), expected_sptd_size)
        self.assertEqual(self.core._WIN_IOCTL_SCSI_PASS_THROUGH_DIRECT, 0x0004D014)

        # 1. Privilege failure (ERROR_ACCESS_DENIED = 5) surfaces explicitly without silent downgrade
        k32_denied = Mock()
        k32_denied.CreateFileW.return_value = (1 << (ctypes.sizeof(ctypes.c_void_p) * 8)) - 1
        with patch.object(self.core, "_win_kernel32", return_value=k32_denied), \
             patch.object(self.core.ctypes, "get_last_error", return_value=5):
            probe_denied = self.core.probe_drive_c2_support("D:", test_lba=150)
        self.assertFalse(probe_denied["supported"])
        self.assertIn("Administrator", probe_denied["detail"])

        # 2. Valid GOOD (0x00) and Recovered Error (0x02 + sense key 0x01) vs Medium Error (0x02 + sense key 0x03)
        def make_k32(scsi_status, sense_bytes, payload_bytes, force_short=0):
            k32 = Mock()

            def fake_ioctl(handle, code, in_ptr, in_size, out_ptr, out_size, ret_ptr, overlapped):
                self.assertEqual(code, 0x0004D014)
                pkt = self.core._WinScsiPassThroughDirectWithSense.from_address(ctypes.addressof(in_ptr.contents) if hasattr(in_ptr, "contents") else ctypes.cast(in_ptr, ctypes.c_void_p).value)
                self.assertEqual(pkt.sptd.Length, expected_sptd_size)
                self.assertEqual(pkt.sptd.DataIn, 1)
                pkt.sptd.ScsiStatus = scsi_status
                actual = max(0, min(len(payload_bytes), int(pkt.sptd.DataTransferLength) - force_short))
                ctypes.memmove(pkt.sptd.DataBuffer, payload_bytes, actual)
                pkt.sptd.DataTransferLength = actual
                for idx, b in enumerate(sense_bytes[:32]):
                    pkt.sense[idx] = b
                return 1

            k32.DeviceIoControl.side_effect = fake_ioctl
            return k32

        sector_payload = (b"\x11\x22" * (2352 // 2)) + (b"\x00" * 294)
        c2_cfg = {
            "supported": True,
            "byte1": 0x04,
            "byte9": 0x12,
            "sector_stride": 2646,
            "c2_offset": 2352,
        }

        # Recovered error (sense key 0x01) succeeds and returns exact audio + C2 mask
        rec_sense = bytearray(18)
        rec_sense[2] = 0x01
        with patch.object(self.core, "_win_kernel32", return_value=make_k32(0x02, bytes(rec_sense), sector_payload)):
            out_pairs = self.core._read_sectors_sgio_c2(99, 150, 1, c2_cfg)
        self.assertEqual(len(out_pairs), 1)
        self.assertEqual(len(out_pairs[0][0]), 2352)
        self.assertEqual(len(out_pairs[0][1]), 294)

        # Unrecovered Medium Error (sense key 0x03, ASC 0x11, ASCQ 0x00) raises OSError instead of silent zero-fill
        med_sense = bytearray(18)
        med_sense[2] = 0x03
        med_sense[12] = 0x11
        with patch.object(self.core, "_win_kernel32", return_value=make_k32(0x02, bytes(med_sense), sector_payload)):
            with self.assertRaisesRegex(OSError, "Win32 SPTD READ CD C2 failed"):
                self.core._read_sectors_sgio_c2(99, 150, 1, c2_cfg)

        # Short transfer length raises OSError instead of returning zero-padded tail bytes
        with patch.object(self.core, "_win_kernel32", return_value=make_k32(0x00, b"", sector_payload, force_short=64)):
            with self.assertRaisesRegex(OSError, "Win32 SPTD READ CD C2 failed"):
                self.core._read_sectors_sgio_c2(99, 150, 1, c2_cfg)

    def test_low_end_encoder_lossless_8_16_24_32bit_tags_art_and_legacy_decoders(self):
        import concurrent.futures
        import io
        import numpy as np
        import low_end_encoder as lee

        self.assertEqual(lee.MAX_WORKERS, 1)
        self.assertFalse(lee.USES_MULTIPROCESSING)
        for prof_name, cfg in lee.LOW_END_PROFILES.items():
            self.assertLessEqual(cfg["max_dict"], 8 * 1024 * 1024, prof_name)

        # 1) 8-bit unsigned mono WAV
        wav8 = self.root / "mono8.wav"
        pcm8 = bytes(((i * 37 + (i // 64) * 13) & 0xFF) for i in range(5000))
        with wave.open(str(wav8), "wb") as wf:
            wf.setparams((1, 1, 22050, len(pcm8), "NONE", "not compressed"))
            wf.writeframes(pcm8)

        # 2) 16-bit stereo WAV spanning stationary + transient blocks (>16384 frames)
        wav16 = self.root / "stereo16.wav"
        t = np.arange(18500, dtype=np.float64)
        l16 = np.clip(np.rint(12000 * np.sin(2 * np.pi * 440 * t / 44100) + 3500 * np.cos(2 * np.pi * 1320 * t / 44100)), -32768, 32767).astype("<i2")
        r16 = np.clip(np.rint(11000 * np.sin(2 * np.pi * 440 * (t - 2) / 44100) + ((t.astype(np.int64) * 97) % 511 - 255)), -32768, 32767).astype("<i2")
        r16[8192:10240] = np.clip((r16[8192:10240].astype(np.int32) * 2) ^ 0x1357, -32768, 32767).astype("<i2")
        pcm16 = np.column_stack([l16, r16]).astype("<i2").tobytes()
        write_stereo_wav_bytes(wav16, pcm16)

        # 3) 24-bit stereo FLAC with embedded metadata + PNG artwork
        flac24 = self.root / "hi24.flac"
        s24 = np.empty((4600, 2), dtype=np.int32)
        idx24 = np.arange(4600, dtype=np.int64)
        s24[:, 0] = (((idx24 * 65537 + 1234567) % 16777216) - 8388608).astype(np.int32)
        s24[0, 0], s24[1, 0] = -8388608, 8388607
        s24[:, 1] = np.clip(s24[:, 0] // 2 + (((idx24 * 7919) % 4096) - 2048), -8388608, 8388607).astype(np.int32)
        self.core.sf.write(str(flac24), s24 << 8, 48000, subtype="PCM_24")
        art_buf = io.BytesIO()
        self.core.Image.new("RGB", (12, 12), "navy").save(art_buf, format="PNG")
        art_png = art_buf.getvalue()
        self.core.write_tags_art_to_file(str(flac24), {"title": "24-Bit Suite", "artist": "LowEnd", "album": "Compat"}, art_png)
        _, expected_pcm24 = self.core.decode_any_audio(str(flac24))

        # 4) 32-bit signed stereo WAV including extreme 32-bit range
        wav32 = self.root / "stereo32.wav"
        idx32 = np.arange(4200, dtype=np.int64)
        l32 = np.clip((idx32 * 1048573 - (1 << 30)), -(1 << 31), (1 << 31) - 1).astype("<i4")
        l32[0], l32[1] = -(1 << 31), (1 << 31) - 1
        r32 = ((l32.astype(np.int64) >> 1) + ((idx32 * 8191) % 65536 - 32768)).astype("<i4")
        pcm32 = np.column_stack([l32, r32]).astype("<i4").tobytes()
        with wave.open(str(wav32), "wb") as wf:
            wf.setparams((2, 4, 96000, 4200, "NONE", "not compressed"))
            wf.writeframes(pcm32)

        cases = [
            ("mono8", wav8, pcm8, "Fast", 1, 1, 22050),
            ("stereo16_fast", wav16, pcm16, "Fast", 2, 2, 44100),
            ("stereo16_agg", wav16, pcm16, "Aggressive", 2, 2, 44100),
            ("hi24_insane", flac24, expected_pcm24, "Insane", 2, 3, 48000),
            ("stereo32", wav32, pcm32, "Fast", 2, 4, 96000),
        ]

        with patch.object(
            concurrent.futures,
            "ProcessPoolExecutor",
            side_effect=AssertionError("low_end backend must not spawn ProcessPoolExecutor"),
        ):
            for label, src, expected_pcm, prof, exp_ch, exp_sw, exp_sr in cases:
                with self.subTest(case=label):
                    out = self.root / f"{label}.7ZLAF"
                    progress_msgs = []
                    convert_track(
                        src,
                        out,
                        prof,
                        self.cancel,
                        progress_msgs.append,
                        encoder_backend="low_end",
                    )
                    raw_header = out.read_bytes()[:6]
                    self.assertEqual(raw_header, self.core.MAGIC_V5)
                    self.assertTrue(any("1 worker" in m for m in progress_msgs))
                    meta_c, pcm_c = self.core.decode_7zlaf(str(out))
                    self.assertEqual(pcm_c, expected_pcm)
                    self.assertEqual((meta_c["channels"], meta_c["sample_width"], meta_c["sample_rate"]), (exp_ch, exp_sw, exp_sr))
                    with patch.object(self.core, "_FAST_LIB", None):
                        meta_py, pcm_py = self.core.decode_7zlaf(str(out))
                    self.assertEqual(pcm_py, expected_pcm)
                    self.assertEqual(meta_py["num_frames"], meta_c["num_frames"])

        # Verify MetadataPage helpers read & rewrite v5 tags/artwork cleanly on low_end output
        hi_out = self.root / "hi24_insane.7ZLAF"
        tags_read, art_read = read_v5_metadata(hi_out, self.cancel, lambda _: None)
        self.assertEqual(tags_read["title"], "24-Bit Suite")
        self.assertEqual(tags_read["artist"], "LowEnd")
        self.assertEqual(art_read, art_png)
        edited = self.root / "hi24_edited.7ZLAF"
        save_v5_metadata_copy(hi_out, edited, {"title": "Retagged"}, True, "", False, False, self.cancel, lambda _: None)
        meta_ed, edited_pcm = self.core.decode_7zlaf(str(edited))
        self.assertEqual(meta_ed["tags"]["title"], "Retagged")
        self.assertEqual(edited_pcm, expected_pcm24)

    def test_encoder_backend_default_classic_validation_and_cancellation(self):
        from low_end_encoder import DEFAULT_ENCODER_BACKEND, ENCODER_BACKEND_V6_STANDARD

        self.assertEqual(DEFAULT_ENCODER_BACKEND, ENCODER_BACKEND_V6_STANDARD)

        # 1) Invalid backend fails explicitly with no silent fallback
        bad_out = self.root / "bad.7ZLAF"
        with self.assertRaisesRegex(ValueError, "Unknown encoder backend"):
            convert_track(self.source, bad_out, "Fast", self.cancel, lambda _: None, encoder_backend="turbo_gpu")
        self.assertFalse(bad_out.exists())

        batch_out = self.root / "batch_bad"
        with self.assertRaisesRegex(ValueError, "Unknown encoder backend"):
            convert_folder(self.root, batch_out, "Fast", False, self.cancel, lambda _: None, encoder_backend="turbo_gpu")

        # 2) Default backend is v6_standard (does not invoke classic encoder unless explicitly selected)
        default_out = self.root / "default_parallel.7ZLAF"
        default_msgs = []
        with patch.object(self.core, "encode_audio_to_7zlaf_v5", side_effect=AssertionError("must not call classic by default")):
            convert_track(self.source, default_out, "Fast", self.cancel, default_msgs.append)
        self.assertTrue(any("V6" in m for m in default_msgs), default_msgs[:4])
        _, dec_default_pcm = self.core.decode_7zlaf(str(default_out))
        self.assertEqual(dec_default_pcm, self.pcm)

        # 3) Explicit classic backend remains preserved and does not invoke low_end family
        classic_out = self.root / "explicit_classic.7ZLAF"
        with patch("media_services.encode_audio_to_7zlaf_v5_low_end", side_effect=AssertionError("must not call low_end when classic selected")), \
             patch.object(self.core.os, "cpu_count", return_value=2):
            convert_track(self.source, classic_out, "Fast", self.cancel, lambda _: None, encoder_backend="classic")
        _, dec_pcm = self.core.decode_7zlaf(str(classic_out))
        self.assertEqual(dec_pcm, self.pcm)

        # 4) Cooperative cancellation in low_end leaves zero partial files or staging directories
        cancel_tok = Cancellation()
        cancel_out = self.root / "cancelled_low_end.7ZLAF"

        def cancel_on_stage2(msg):
            if "Stage 2/3" in msg:
                cancel_tok.cancel()

        with self.assertRaises(OperationCancelled):
            convert_track(self.source, cancel_out, "Fast", cancel_tok, cancel_on_stage2, encoder_backend="low_end")
        self.assertFalse(cancel_out.exists())
        self.assertFalse(any(self.root.glob(".7zlaf-*")))

    def test_low_end_encoder_wav_truncation_and_partial_frame_guards(self):
        import low_end_encoder as lee

        # 1) WAV data chunk declares 4000 bytes, file truncated mid-stream at 1200 bytes
        trunc_wav = self.root / "truncated_header.wav"
        valid_bytes = self.source.read_bytes()
        trunc_wav.write_bytes(valid_bytes[:-800])
        out1 = self.root / "trunc1.7ZLAF"
        with self.assertRaisesRegex(ValueError, "Truncated WAV"):
            convert_track(trunc_wav, out1, "Fast", self.cancel, lambda _: None, encoder_backend="low_end")
        self.assertFalse(out1.exists())

        # 2) WAV data chunk size is not a multiple of frame size (partial frame in header)
        partial_hdr_wav = self.root / "partial_frame_hdr.wav"
        riff_body = bytearray(valid_bytes[:-1])
        # Patch RIFF size and data chunk size to match the odd-byte file size so only frame alignment fails
        data_idx = riff_body.find(b"data")
        self.assertGreater(data_idx, 0)
        odd_data_len = len(riff_body) - (data_idx + 8)
        struct.pack_into("<I", riff_body, 4, len(riff_body) - 8)
        struct.pack_into("<I", riff_body, data_idx + 4, odd_data_len)
        partial_hdr_wav.write_bytes(bytes(riff_body))
        out2 = self.root / "trunc2.7ZLAF"
        with self.assertRaisesRegex(ValueError, "multiple of .*frame size"):
            convert_track(partial_hdr_wav, out2, "Fast", self.cancel, lambda _: None, encoder_backend="low_end")
        self.assertFalse(out2.exists())

        # 3) Mid-stream truncation AFTER yielding the first chunk (verifies yielded-prefix hash cannot pass)
        big_wav = self.root / "multi_chunk.wav"
        write_stereo_wav_bytes(big_wav, self.pcm * 10)  # 2,500 frames > 1,024-frame chunk
        real_wave_open = wave.open

        class _TruncatingWaveReader:
            def __init__(self, inner):
                self._inner = inner
                self._calls = 0

            def __enter__(self):
                return self

            def __exit__(self, *args):
                self._inner.close()

            def __getattr__(self, name):
                return getattr(self._inner, name)

            def readframes(self, n):
                self._calls += 1
                if self._calls == 1:
                    return self._inner.readframes(n)
                return b""

        def _open_truncating_on_target(path, mode="rb"):
            wf = real_wave_open(path, mode)
            if str(path) == str(big_wav) and "r" in mode:
                return _TruncatingWaveReader(wf)
            return wf

        out3 = self.root / "trunc_after_yield.7ZLAF"
        with patch.object(lee, "STREAM_FRAMES_PER_CHUNK", 1024), \
             patch.object(lee.wave, "open", side_effect=_open_truncating_on_target):
            with self.assertRaisesRegex(ValueError, "Truncated WAV audio"):
                convert_track(big_wav, out3, "Fast", self.cancel, lambda _: None, encoder_backend="low_end")
        self.assertFalse(out3.exists())

        # 3b) Mid-stream partial-byte PCM frame on second chunk must also raise ValueError and publish nothing
        class _PartialFrameWaveReader(_TruncatingWaveReader):
            def readframes(self, n):
                self._calls += 1
                if self._calls == 1:
                    return self._inner.readframes(n)
                return b"\x01\x02\x03"

        out3b = self.root / "partial_after_yield.7ZLAF"
        with patch.object(lee, "STREAM_FRAMES_PER_CHUNK", 1024), \
             patch.object(
                 lee.wave,
                 "open",
                 side_effect=lambda p, m="rb": _PartialFrameWaveReader(real_wave_open(p, m))
                 if (str(p) == str(big_wav) and "r" in m)
                 else real_wave_open(p, m),
             ):
            with self.assertRaisesRegex(ValueError, "Truncated WAV PCM frame"):
                convert_track(big_wav, out3b, "Fast", self.cancel, lambda _: None, encoder_backend="low_end")
        self.assertFalse(out3b.exists())

        # 4) Corrupt non-RIFF .wav must raise explicitly without falling back to FFmpeg/decode_any_audio
        bogus_wav = self.root / "not_a_riff.wav"
        bogus_wav.write_bytes(b"NOT_RIFF_DATA_0123456789ABCDEF")
        out4 = self.root / "bogus.7ZLAF"
        with patch.object(self.core, "decode_any_audio", side_effect=AssertionError("must not fallback")):
            with self.assertRaisesRegex(ValueError, "Invalid WAV header"):
                convert_track(bogus_wav, out4, "Fast", self.cancel, lambda _: None, encoder_backend="low_end")
        self.assertFalse(out4.exists())

    def test_low_end_encoder_ffmpeg_post_yield_error_partial_frame_and_format_guards(self):
        import io
        import low_end_encoder as lee

        fake_mp3 = self.root / "stream_input.mp3"
        fake_mp3.write_bytes(b"ID3-fake-compressed-stream")

        valid_probe = {
            "streams": [
                {
                    "codec_type": "audio",
                    "codec_name": "mp3",
                    "sample_rate": "44100",
                    "channels": 2,
                    "sample_fmt": "fltp",
                    "duration": "2.0",
                }
            ],
            "format": {"duration": "2.0"},
        }

        class _FakePopen:
            def __init__(self, stdout_bytes: bytes, stderr_bytes: bytes, returncode: int, stderr_fp):
                self.stdout = io.BytesIO(stdout_bytes)
                self.returncode = returncode
                if stderr_fp is not None and stderr_bytes:
                    stderr_fp.write(stderr_bytes)
                    stderr_fp.flush()

            def wait(self, timeout=None):
                return self.returncode

            def poll(self):
                return self.returncode

            def kill(self):
                pass

        # 1) FFmpeg yields >1 full chunk, then exits non-zero with stderr -> must raise bounded stderr, NO fallback, NO output
        chunk_bytes = 1024 * 4  # 1024 stereo 16-bit frames
        prefix_plus_tail = (self.pcm * 4)[: chunk_bytes + 512]
        out_fail = self.root / "ffmpeg_fail.7ZLAF"
        with patch.object(lee, "STREAM_FRAMES_PER_CHUNK", 1024), \
             patch.object(self.core, "HAS_SOUNDFILE", False), \
             patch.object(self.core, "FFMPEG_BIN", "ffmpeg-mock"), \
             patch.object(self.core, "_ffprobe_info", return_value=valid_probe), \
             patch.object(self.core, "decode_any_audio", side_effect=AssertionError("must not fallback to decode_any_audio")), \
             patch.object(
                 lee.subprocess,
                 "Popen",
                 side_effect=lambda cmd, stdout=None, stderr=None, creationflags=0: _FakePopen(
                     prefix_plus_tail,
                     b"Error while decoding stream #0:0: Invalid data found when processing input\n",
                     1,
                     stderr,
                 ),
             ):
            with self.assertRaisesRegex(RuntimeError, r"exit code 1.*Invalid data found"):
                convert_track(fake_mp3, out_fail, "Fast", self.cancel, lambda _: None, encoder_backend="low_end")
        self.assertFalse(out_fail.exists())
        self.assertFalse(any(self.root.glob(".7zlaf-*")))

        # 2) FFmpeg exits 0 but emits a trailing partial PCM frame -> must raise ValueError, NO output
        out_partial = self.root / "ffmpeg_partial.7ZLAF"
        with patch.object(lee, "STREAM_FRAMES_PER_CHUNK", 1024), \
             patch.object(self.core, "HAS_SOUNDFILE", False), \
             patch.object(self.core, "FFMPEG_BIN", "ffmpeg-mock"), \
             patch.object(self.core, "_ffprobe_info", return_value=valid_probe), \
             patch.object(self.core, "decode_any_audio", side_effect=AssertionError("must not fallback")), \
             patch.object(
                 lee.subprocess,
                 "Popen",
                 side_effect=lambda cmd, stdout=None, stderr=None, creationflags=0: _FakePopen(
                     self.pcm[:4096] + b"\x01\x02\x03",
                     b"",
                     0,
                     stderr,
                 ),
             ):
            with self.assertRaisesRegex(ValueError, "partial PCM frame"):
                convert_track(fake_mp3, out_partial, "Fast", self.cancel, lambda _: None, encoder_backend="low_end")
        self.assertFalse(out_partial.exists())

        # 3) Missing sample_rate / channels in ffprobe must fail explicitly rather than defaulting to 44100/2
        bad_probe = {"streams": [{"codec_type": "audio", "codec_name": "mp3", "sample_rate": "N/A", "channels": 0}]}
        out_missing_fmt = self.root / "ffmpeg_missing_fmt.7ZLAF"
        with patch.object(self.core, "HAS_SOUNDFILE", False), \
             patch.object(self.core, "FFMPEG_BIN", "ffmpeg-mock"), \
             patch.object(self.core, "_ffprobe_info", return_value=bad_probe), \
             patch.object(self.core, "decode_any_audio", side_effect=AssertionError("must not fallback")):
            with self.assertRaisesRegex(ValueError, "refusing to assume default 44100 Hz / 2ch"):
                convert_track(fake_mp3, out_missing_fmt, "Fast", self.cancel, lambda _: None, encoder_backend="low_end")
        self.assertFalse(out_missing_fmt.exists())

    def test_low_end_encoder_preserves_classic_widths_for_float_wav_extensible24_and_aiff32(self):
        import numpy as np

        t = np.arange(3200, dtype=np.float64)
        # 1) 32-bit IEEE float WAV & AIFF-C: Python 3.13+ wave.open returns raw float32 bytes if unchecked,
        # and libsndfile int16 reads truncate [-1, 1] floats to 0 unless scaled; verify low_end produces
        # full-scale 16-bit integer PCM (sample_width == 2) matching FFmpeg pcm_s16le.
        flt_wav = self.root / "ieee_float32.wav"
        flt_aiff = self.root / "ieee_float32.aiff"
        flt_sig = np.column_stack([
            0.65 * np.sin(2 * np.pi * 440.0 * t / 48000.0),
            0.55 * np.cos(2 * np.pi * 660.0 * t / 48000.0),
        ]).astype(np.float32)
        self.core.sf.write(str(flt_wav), flt_sig, 48000, format="WAV", subtype="FLOAT")
        self.core.sf.write(str(flt_aiff), flt_sig, 48000, format="AIFF", subtype="FLOAT")
        expected_flt_i16 = np.clip(np.rint(flt_sig.astype(np.float64) * 32768.0), -32768.0, 32767.0).astype("<i2").tobytes()
        classic_flt_aiff_meta, classic_flt_aiff_pcm = self.core.decode_any_audio(str(flt_aiff))
        self.assertEqual(classic_flt_aiff_meta["sample_width"], 2)
        if "FFmpeg" in classic_flt_aiff_meta.get("mode_label", ""):
            self.assertEqual(classic_flt_aiff_pcm, expected_flt_i16)

        for label, src_flt in (("wav_flt", flt_wav), ("aiff_flt", flt_aiff)):
            flt_out = self.root / f"{label}.7ZLAF"
            convert_track(src_flt, flt_out, "Fast", self.cancel, lambda _: None, encoder_backend="low_end")
            dec_flt_meta, dec_flt_pcm = self.core.decode_7zlaf(str(flt_out))
            self.assertEqual(dec_flt_meta["sample_width"], 2, label)
            self.assertEqual(dec_flt_meta["sample_rate"], 48000, label)
            self.assertEqual(dec_flt_pcm, expected_flt_i16, label)

        # 2) WAVE_FORMAT_EXTENSIBLE (0xFFFE) 24-bit integer WAV: verify sample_width == 3 & exact 24-bit PCM
        ext24_wav = self.root / "extensible24.wav"
        s24_vals = np.column_stack([
            (((t.astype(np.int64) * 32771) % 16777216) - 8388608).astype(np.int32),
            (((t.astype(np.int64) * 19937) % 16777216) - 8388608).astype(np.int32),
        ])
        raw24 = (s24_vals.astype("<i4").view(np.uint8).reshape(-1, 4)[:, :3]).tobytes()
        subfmt_pcm = b"\x01\x00\x00\x00\x00\x00\x10\x00\x80\x00\x00\xaa\x00\x38\x9b\x71"
        fmt_ext = struct.pack("<HHIIHHHHI16s", 0xFFFE, 2, 48000, 48000 * 6, 6, 24, 22, 24, 0x3, subfmt_pcm)
        riff_payload = b"WAVE" + b"fmt " + struct.pack("<I", len(fmt_ext)) + fmt_ext + b"data" + struct.pack("<I", len(raw24)) + raw24
        ext24_wav.write_bytes(b"RIFF" + struct.pack("<I", len(riff_payload)) + riff_payload)

        ext24_out = self.root / "extensible24.7ZLAF"
        convert_track(ext24_wav, ext24_out, "Fast", self.cancel, lambda _: None, encoder_backend="low_end")
        dec24_meta, dec24_pcm = self.core.decode_7zlaf(str(ext24_out))
        self.assertEqual((dec24_meta["channels"], dec24_meta["sample_width"], dec24_meta["sample_rate"]), (2, 3, 48000))
        self.assertEqual(dec24_pcm, raw24)

        # 3) 32-bit integer AIFF via libsndfile streaming: verify sample_width == 4 & exact 32-bit PCM
        aiff32 = self.root / "pcm32.aiff"
        s32_vals = np.column_stack([
            ((t.astype(np.int64) * 1048583) - (1 << 29)).astype(np.int32),
            ((t.astype(np.int64) * -524287) + (1 << 28)).astype(np.int32),
        ])
        self.core.sf.write(str(aiff32), s32_vals, 96000, format="AIFF", subtype="PCM_32")
        classic_aiff_meta, classic_aiff_pcm = self.core.decode_any_audio(str(aiff32))
        self.assertEqual(classic_aiff_meta["sample_width"], 4)

        aiff32_out = self.root / "pcm32_aiff.7ZLAF"
        convert_track(aiff32, aiff32_out, "Fast", self.cancel, lambda _: None, encoder_backend="low_end")
        dec32_meta, dec32_pcm = self.core.decode_7zlaf(str(aiff32_out))
        self.assertEqual((dec32_meta["channels"], dec32_meta["sample_width"], dec32_meta["sample_rate"]), (2, 4, 96000))
        self.assertEqual(dec32_pcm, classic_aiff_pcm)

    def test_low_end_encoder_artwork_cancellation_and_optional_warning(self):
        import low_end_encoder as lee

        self.assertTrue(hasattr(lee, "_verify_decoded_sha256"))
        self.assertFalse(hasattr(lee, "_verify_decoded_sha256_bounded"))

        # 1) Cancellation inside _compress_artwork_bounded must propagate (never swallowed by broad except)
        calls = 0

        def cancel_inside_lzma():
            nonlocal calls
            calls += 1
            if calls >= 2:
                raise OperationCancelled("Job cancelled during artwork LZMA2")

        with self.assertRaises(OperationCancelled):
            lee._compress_artwork_bounded(self.core, b"\x89PNG\r\n\x1a\n" + b"A" * 4096, 4 * 1024 * 1024, cancel_inside_lzma)

        # 2) Corrupt image bytes emit an explicit warning when optional PNG optimization fails, while keeping raw bytes lossless
        warnings = []
        corrupt_art = b"NOT_AN_IMAGE_PAYLOAD_1234567890"
        stored, info = lee._compress_artwork_bounded(
            self.core,
            corrupt_art,
            4 * 1024 * 1024,
            lambda: None,
            warn_cb=warnings.append,
        )
        self.assertEqual(self.core.decompress_artwork(stored), corrupt_art)
        if lee._PIL_Image is not None:
            self.assertTrue(any("Optional PNG artwork re-optimization skipped" in w for w in warnings))
        self.assertEqual(info["orig_bytes"], len(corrupt_art))

    def test_low_end_encoder_covariance_recurrences_match_naive_2d_matrices(self):
        import numpy as np
        import low_end_encoder as lee

        rng = np.random.default_rng(7042026)
        n = 513
        t = np.arange(n, dtype=np.float64)
        xf = np.rint(
            18000.0 * np.sin(2 * np.pi * 7.3 * t / n)
            + 6500.0 * np.cos(2 * np.pi * 31.0 * t / n)
            + rng.integers(-1500, 1501, size=n)
        ).astype(np.float64)
        # Include sharp boundary values so head/tail recurrence corrections are exercised heavily
        xf[0], xf[1], xf[-2], xf[-1] = -32768.0, 31999.0, 29500.0, -31000.0

        for p in (1, 4, 8, 12, 24):
            Xs = np.column_stack([xf[p - 1 - j : n - 1 - j] for j in range(p)])
            y_target = xf[p:n]
            naive_G = Xs.T @ Xs
            naive_rhs = Xs.T @ y_target
            naive_energy = float(y_target @ y_target)

            G, rhs, y_energy = lee._exact_cov_1d(xf, p)
            self.assertTrue(np.allclose(G, naive_G, rtol=1e-12, atol=1e-6), f"G mismatch at p={p}")
            self.assertTrue(np.allclose(rhs, naive_rhs, rtol=1e-12, atol=1e-6), f"rhs mismatch at p={p}")
            self.assertAlmostEqual(y_energy, naive_energy, delta=max(1.0, abs(naive_energy) * 1e-12))

            for rad in (0, 1, 2):
                c_taps = 2 * rad + 1
                yf = np.rint(0.75 * xf + rng.integers(-4000, 4001, size=n)).astype(np.float64)
                yf[0], yf[-1] = 32767.0, -32760.0
                yf_pad = np.pad(yf, (rad, rad), mode="constant")
                Ys = np.column_stack([yf_pad[p + j : n + j] for j in range(c_taps)])

                naive_G_xy = Xs.T @ Ys
                naive_G_yy = Ys.T @ Ys
                naive_rhs_y = Ys.T @ y_target

                G_xy, G_yy, rhs_y = lee._exact_cross_cov(xf, yf_pad, p, c_taps, G, rhs)
                self.assertTrue(np.allclose(G_xy, naive_G_xy, rtol=1e-12, atol=1e-6), f"G_xy mismatch p={p}, rad={rad}")
                self.assertTrue(np.allclose(G_yy, naive_G_yy, rtol=1e-12, atol=1e-6), f"G_yy mismatch p={p}, rad={rad}")
                self.assertTrue(np.allclose(rhs_y, naive_rhs_y, rtol=1e-12, atol=1e-6), f"rhs_y mismatch p={p}, rad={rad}")

    def test_cd_rip_output_filename_sanitization_and_wav_metadata_embedding(self):
        import io
        import PIL.Image
        from media_services import (
            CD_RIP_FORMAT_WAV,
            cd_rip_output_filename,
            decode_track,
            rip_tracks,
        )

        # Generic or empty titles fall back to Track NN.<ext>
        self.assertEqual(cd_rip_output_filename(1, CD_RIP_FORMAT_WAV, None), "Track 01.wav")
        self.assertEqual(cd_rip_output_filename(1, CD_RIP_FORMAT_WAV, "Track 01"), "Track 01.wav")
        self.assertEqual(cd_rip_output_filename(2, ".7zlaf", "Audio Track 2"), "Track 02.7ZLAF")
        self.assertEqual(cd_rip_output_filename(3, CD_RIP_FORMAT_WAV, "   ...   "), "Track 03.wav")

        # Resolved/manual titles produce sanitized NN - <Title>.<ext> safe on Windows & Linux
        self.assertEqual(
            cd_rip_output_filename(1, CD_RIP_FORMAT_WAV, 'Prelude: Dawn / " Dusk "?* . '),
            "01 - Prelude_ Dawn _ _ Dusk ___.wav",
        )
        self.assertEqual(cd_rip_output_filename(4, ".7zlaf", "CON"), "04 - _CON.7ZLAF")

        # End-to-end WAV rip embeds ID3v2 tags + artwork with bit-exact PCM and title-based filename
        img = PIL.Image.new("RGB", (6, 6), (20, 110, 210))
        buf = io.BytesIO()
        img.save(buf, format="PNG")
        art_png = buf.getvalue()

        cd_pcm = (b"\x10\x02\xf0\xfd" * (588 * 2))
        tracks = [
            {"track": 1, "start_lba": 0, "sectors": 2, "duration": 2 / 75, "title": "Track 01"},
            {"track": 2, "start_lba": 2, "sectors": 2, "duration": 2 / 75, "title": "Track 02"},
        ]
        toc = {"device": "wav-meta-cd", "leadout_lba": 4, "tracks": tracks}
        resolved_meta = {
            "artist": "Studio Ensemble",
            "album": "Beta6 Sessions",
            "year": "2026",
            "manual_override": True,
            "tracks": [
                {"track": 1, "title": 'Overture: Part 1/2?'},
                {"track": 2, "title": ""},
            ],
        }
        wav_dir = self.root / "wav_tagged_rips"

        def fake_rip(_dev, _info, wav_out, *_a, **_kw):
            with wave.open(str(wav_out), "wb") as wf:
                wf.setnchannels(2)
                wf.setsampwidth(2)
                wf.setframerate(44100)
                wf.writeframes(cd_pcm)
            return {"crc32": "1234abcd", "engine": "mock-cd", "retries": 0}

        with patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip):
            summary = rip_tracks(
                toc,
                tracks,
                wav_dir,
                self.cancel,
                lambda _m: None,
                artwork=art_png,
                output_format=CD_RIP_FORMAT_WAV,
                metadata=resolved_meta,
            )
        self.assertIn("Ripped 2 tracks", summary)
        wav1 = wav_dir / "01 - Overture_ Part 1_2_.wav"
        wav2 = wav_dir / "Track 02.wav"
        self.assertTrue(wav1.is_file())
        self.assertTrue(wav2.is_file())
        self.assertFalse((wav_dir / "Track 01.wav").exists())

        from mutagen.wave import WAVE

        meta1, dec1 = decode_track(wav1, self.cancel, lambda _m: None)
        meta2, dec2 = decode_track(wav2, self.cancel, lambda _m: None)
        self.assertEqual(dec1, cd_pcm)
        self.assertEqual(dec2, cd_pcm)
        self.assertEqual(meta1["tags"]["title"], "Overture: Part 1/2?")
        self.assertEqual(meta1["tags"]["artist"], "Studio Ensemble")
        self.assertEqual(meta1["tags"]["album"], "Beta6 Sessions")
        self.assertEqual(meta1["tags"]["year"], "2026")
        self.assertEqual(WAVE(str(wav1)).tags["TRCK"].text[0], "01/02")
        self.assertEqual(meta1["art_bytes"], art_png)
        self.assertEqual(meta2["tags"]["artist"], "Studio Ensemble")
        self.assertEqual(meta2["tags"]["album"], "Beta6 Sessions")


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




class DirectCdAndStreamEngineTests(unittest.TestCase):
    def test_optical_drive_coordinator_blocks_concurrent_claims_and_releases(self):
        from media_services import claim_optical_drive, optical_drive_owner, release_optical_drive

        claim = claim_optical_drive("D:", "direct CD playback")
        try:
            self.assertEqual(optical_drive_owner("d:\\"), "direct CD playback")
            with self.assertRaisesRegex(RuntimeError, "busy.*direct CD playback"):
                claim_optical_drive("d:", "CD rip")
        finally:
            release_optical_drive(claim)
        self.assertEqual(optical_drive_owner("D:"), "")

    def test_direct_cd_pcm_source_reads_seeks_loops_and_bounds_cache(self):
        import numpy as np
        from media_services import DirectCdPcmSource, claim_optical_drive, optical_drive_owner

        total_sectors = 400
        def fake_reader(abs_lba, count):
            out = bytearray()
            for off in range(count):
                val = ((abs_lba + off) % 30000) - 15000
                sec = np.full((588, 2), val, dtype="<i2").tobytes()
                out.extend(sec)
            return bytes(out)

        claim = claim_optical_drive("E:", "direct CD playback")
        src = DirectCdPcmSource("E:", 150, total_sectors, claim=claim, reader=fake_reader)
        try:
            src.start()
            self.assertEqual(optical_drive_owner("E:"), "direct CD playback")
            pos, chunk, next_pos, ended = src.read_window(0, 1000, loop_track=False)
            self.assertEqual(pos, 0)
            self.assertEqual(chunk.shape, (1000, 2))
            self.assertEqual(int(chunk[0, 0]), 150 - 15000)
            self.assertEqual(int(chunk[588, 0]), 151 - 15000)
            self.assertEqual(next_pos, 1000)
            self.assertFalse(ended)

            # Seek near end of track and verify bounded cache + loop_track wrap
            near_end = (total_sectors * 588) - 200
            src.notify_seek(near_end)
            _, tail_chunk, wrapped_pos, ended_loop = src.read_window(near_end, 500, loop_track=True)
            self.assertEqual(tail_chunk.shape, (500, 2))
            self.assertEqual(wrapped_pos, 300)
            self.assertFalse(ended_loop)
            self.assertLessEqual(len(src._sector_pcm), src.MAX_AHEAD_SECTORS + src.KEEP_BEHIND_SECTORS + src.CHUNK_SECTORS + 4)

            # Without loop_track, reading to end sets ended=True
            _, end_chunk, final_pos, ended_noloop = src.read_window(near_end, 500, loop_track=False)
            self.assertEqual(end_chunk.shape, (200, 2))
            self.assertEqual(final_pos, total_sectors * 588)
            self.assertTrue(ended_noloop)
        finally:
            src.close()
        self.assertEqual(optical_drive_owner("E:"), "")

    def test_direct_cd_pcm_source_never_conceals_or_zero_fills_failed_sector(self):
        import numpy as np
        from media_services import DirectCdPcmSource

        def failing_reader(abs_lba, count):
            if abs_lba <= 260 < abs_lba + count:
                raise OSError("Medium error / unrecovered read error")
            return np.ones((count * 588, 2), dtype="<i2").tobytes()

        src = DirectCdPcmSource("E:", 150, 150, reader=failing_reader)
        try:
            with self.assertRaisesRegex(RuntimeError, "Medium error|stopped"):
                src.start()
                src.read_window(110 * 588, 588, loop_track=False)
        finally:
            src.close()

    def test_direct_cd_c2_error_stops_without_zero_fill_concealment(self):
        import numpy as np
        from media_services import DirectCdPcmSource, classic_core

        core = classic_core()
        good_sector = np.full((588, 2), 1234, dtype="<i2").tobytes()

        def fake_c2(handle, lba, count, cfg):
            if lba <= 202 < lba + count:
                return True, good_sector * count, [202 - lba]
            return True, good_sector * count, []

        src = DirectCdPcmSource("E:", 200, 10, use_c2=True, c2_cfg={"supported": True})
        with patch.object(core, "_win_cd_open", return_value=99, create=True), \
             patch.object(core, "_win_cd_close", return_value=None, create=True), \
             patch.object(os, "open", return_value=99), \
             patch.object(os, "close", return_value=None), \
             patch.object(core, "_read_sectors_sgio_c2", side_effect=fake_c2):
            with self.assertRaisesRegex(RuntimeError, "Unrecoverable CD C2/read error at LBA 202"):
                src.start()
            src.close()

    def test_audio_engine_dsp_bypass_status_is_honest_on_shared_output(self):
        import numpy as np
        from media_services import DirectCdPcmSource, classic_core

        core = classic_core()
        engine = core.AudioEngine()
        try:
            src = DirectCdPcmSource(
                "E:",
                150,
                20,
                reader=lambda lba, count: np.zeros((count * 588, 2), dtype="<i2").tobytes(),
            )
            src.start()
            meta = {"sample_rate": 44100, "channels": 2, "sample_width": 2, "duration": 20 / 75.0}
            engine.load_stream(meta, src, autoplay=False, dsp_bypass=True)
            status, bitperfect = engine.get_output_status()
            self.assertFalse(bitperfect)
            self.assertIn("not bit-perfect", status)
            self.assertIn("DSP bypassed", status)
        finally:
            engine.close_stream()


class TkFreeBackendRegressionTests(unittest.TestCase):
    FORBIDDEN_IMPORTS = frozenset({
        "tkinter",
        "_tkinter",
        "ttk",
        "filedialog",
        "messagebox",
        "simpledialog",
        "ImageTk",
        "PIL.ImageTk",
        "moderngl",
    })
    FORBIDDEN_UI_SYMBOLS = frozenset({
        "SevenZLAFStudioApp",
        "OnlineLookupDialog",
        "SpectrumVisualizer",
        "VerboseTerminalDock",
        "AeroGPURenderer",
        "_HeroLabelProxy",
        "_HeroSeekProxy",
        "choose_directory_native",
        "_pil_to_tk_photo",
        "_rgb_bytes_to_tk_photo",
        "_rgba_bytes_to_tk_photo",
        "_make_aero_9slice_photo",
        "_make_aero_jewel_case_photo",
        "_make_terminal_icon_photo",
        "detect_display_refresh_rate",
        "_get_ipc_socket_path",
        "_send_to_existing_instance",
    })
    REQUIRED_BACKEND_SYMBOLS = (
        "MUSICBRAINZ_USER_AGENT",
        "CHANGELOG_DATA",
        "MAGIC_V5",
        "HDR_V5_FMT",
        "HDR_V5_SIZE",
        "PROFILES",
        "AudioEngine",
        "DirectCDStreamEngine",
        "Galois16",
        "decode_7zlaf",
        "decode_any_audio",
        "encode_audio_to_7zlaf_v5",
        "encode_audio_with_backend",
        "run_studio_encoder_benchmark",
        "update_7zlaf_v5_tags_art",
        "compress_artwork_lossless",
        "decompress_artwork",
        "extract_any_metadata_and_art",
        "find_folder_cover_art",
        "search_musicbrainz_online",
        "search_itunes_online",
        "fetch_first_available_art",
        "list_audio_output_devices",
        "detect_optical_drives",
        "control_optical_tray",
        "eject_optical_drive",
        "close_optical_tray",
        "get_optical_tray_state",
        "toggle_optical_tray",
        "read_cd_toc",
        "read_audio_cd_toc",
        "rip_cd_track_to_wav",
        "probe_drive_c2_support",
        "query_ctdb",
        "ctdb_verify_disc",
        "ctdb_repair_disc",
        "fetch_cd_metadata_and_art_full",
        "_bootstrap_shared_v6_encoder",
    )

    def test_windows_and_linux_backends_have_no_tk_imports_or_classic_ui_classes(self):
        import ast
        from sync_changelog import extract_history

        repo_root = Path(__file__).resolve().parent.parent
        backend_paths = (
            repo_root / "windows" / "src" / "7zlaf_player.py",
            repo_root / "linux" / "7ZLAF_Studio_Portable" / "7zlaf_player.py",
        )
        for backend_path in backend_paths:
            with self.subTest(backend=str(backend_path)):
                src = backend_path.read_text(encoding="utf-8")
                tree = ast.parse(src, filename=str(backend_path))
                code_obj = compile(src, str(backend_path), "exec")

                defined_names = set()
                for node in ast.walk(tree):
                    if isinstance(node, ast.Import):
                        for alias in node.names:
                            self.assertNotIn(alias.name, self.FORBIDDEN_IMPORTS)
                            self.assertFalse(alias.name.startswith("tkinter"))
                    elif isinstance(node, ast.ImportFrom):
                        mod = node.module or ""
                        self.assertNotIn(mod, self.FORBIDDEN_IMPORTS)
                        self.assertFalse(mod.startswith("tkinter"))
                        for alias in node.names:
                            self.assertNotIn(alias.name, self.FORBIDDEN_IMPORTS)
                    elif isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef)):
                        defined_names.add(node.name)
                        self.assertNotIn(node.name, self.FORBIDDEN_UI_SYMBOLS)
                    elif isinstance(node, ast.Assign):
                        for target in node.targets:
                            if isinstance(target, ast.Name):
                                defined_names.add(target.id)
                    elif isinstance(node, ast.Attribute) and isinstance(node.value, ast.Name):
                        self.assertNotIn(
                            node.value.id,
                            ("tk", "ttk", "filedialog", "messagebox", "simpledialog", "ImageTk", "moderngl"),
                        )

                for req in self.REQUIRED_BACKEND_SYMBOLS:
                    self.assertIn(req, defined_names, f"Missing backend symbol {req} in {backend_path}")
                for forbidden in self.FORBIDDEN_UI_SYMBOLS:
                    self.assertNotIn(forbidden, code_obj.co_names)
                self.assertGreaterEqual(len(extract_history(src)), 35)

    def test_backend_and_media_services_import_cleanly_when_tkinter_is_blocked(self):
        preview_dir = Path(__file__).resolve().parent
        script = (
            "import json, os, sys\n"
            "os.environ['QT_QPA_PLATFORM'] = 'offscreen'\n"
            "for blocked in ('tkinter', '_tkinter', 'tkinter.ttk', 'tkinter.filedialog',\n"
            "                'tkinter.messagebox', 'tkinter.simpledialog', 'PIL.ImageTk', 'moderngl'):\n"
            "    sys.modules[blocked] = None\n"
            f"sys.path.insert(0, {str(preview_dir)!r})\n"
            "import media_services\n"
            "core = media_services.backend_core()\n"
            "assert core is media_services.classic_core()\n"
            "assert sys.modules.get('tkinter') is None\n"
            "assert sys.modules.get('_tkinter') is None\n"
            "for ui_sym in ('tk', 'ttk', 'ImageTk', 'SevenZLAFStudioApp', 'OnlineLookupDialog',\n"
            "               'SpectrumVisualizer', 'VerboseTerminalDock', 'AeroGPURenderer'):\n"
            "    assert not hasattr(core, ui_sym), ui_sym\n"
            "engine = core.AudioEngine()\n"
            "engine.close_stream()\n"
            "print(json.dumps({'ok': True, 'module': core.__name__, 'has_changelog': bool(core.CHANGELOG_DATA)}))\n"
        )
        proc = subprocess.run(
            [sys.executable, "-c", script],
            cwd=str(preview_dir),
            capture_output=True,
            text=True,
            timeout=60,
        )
        self.assertEqual(
            proc.returncode,
            0,
            f"Tk-blocked backend import failed:\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}",
        )
        self.assertIn('"ok": true', proc.stdout)


if __name__ == "__main__":
    unittest.main()
