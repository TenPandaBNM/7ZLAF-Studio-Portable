"""Deterministic integration tests for WAV / .7ZLAF v5 CD ripping, CTDB/C2 integrity, and DiscPage UI."""

import array
import base64
import hashlib
import io
import os
import sys
import tempfile
import threading
import time
import unittest
import wave
import zlib
from contextlib import ExitStack
from pathlib import Path
from unittest.mock import patch

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

sys.path.insert(0, str(Path(__file__).resolve().parent))

import numpy as np
import PIL.Image
from PySide6.QtCore import QSettings, QSignalBlocker
from PySide6.QtTest import QTest
from PySide6.QtWidgets import QApplication, QMessageBox

from audio_queue import CDTrackItem
from low_end_encoder import (
    ENCODER_BACKEND_CLASSIC,
    ENCODER_BACKEND_LOW_END,
    ENCODER_BACKEND_LOW_END_PARALLEL,
    ENCODER_BACKENDS_BY_ID,
    EncoderBackendSpec,
    encode_audio_to_7zlaf_v5_low_end,
)
import media_services
from media_services import (
    CD_READ_MODE_FAST,
    CD_READ_MODE_SECURE,
    CD_RIP_FORMAT_7ZLAF,
    CD_RIP_FORMAT_WAV,
    DEFAULT_CD_READ_MODE,
    DEFAULT_CD_RIP_FORMAT,
    Cancellation,
    DirectCdPcmSource,
    OperationCancelled,
    cd_rip_output_filename,
    classic_core,
    decode_track,
    fetch_manual_result_artwork,
    normalize_cd_read_mode,
    normalize_cd_rip_format,
    open_direct_cd_track,
    read_v5_metadata,
    rip_tracks,
    search_online_metadata,
)
from qt_preview import PreviewWindow


def _write_stereo_cd_wav(path: Path, pcm: bytes) -> None:
    assert len(pcm) % 4 == 0
    with wave.open(str(path), "wb") as handle:
        handle.setnchannels(2)
        handle.setsampwidth(2)
        handle.setframerate(44100)
        handle.writeframes(pcm)


def _make_fake_cd_track_pcms(sector_counts: tuple[int, ...]) -> list[bytes]:
    pcms: list[bytes] = []
    sample_idx = 0
    for t_idx, sectors in enumerate(sector_counts, 1):
        u16 = array.array("H")
        for _ in range(int(sectors) * 588):
            left = ((sample_idx * 97 + t_idx * 1201) ^ 0x3C5A) & 0xFFFF
            right = ((sample_idx * 163 + t_idx * 733) ^ 0xC3A5) & 0xFFFF
            u16.append(left)
            u16.append(right)
            sample_idx += 1
        if sys.byteorder != "little":
            u16.byteswap()
        pcms.append(u16.tobytes())
    return pcms


def _make_cover_png(color=(28, 124, 210), size=(12, 10)) -> bytes:
    buf = io.BytesIO()
    img = PIL.Image.new("RGB", size, color)
    for x in range(size[0]):
        img.putpixel((x, x % size[1]), (250, 220, 40))
    img.save(buf, format="PNG")
    return buf.getvalue()


def _build_ctdb_fixture(core, sector_counts: tuple[int, ...], npar: int = 8, stride_samples: int = 2940):
    gf = core.Galois16.get()
    track_pcms = _make_fake_cd_track_pcms(sector_counts)
    full_pcm = b"".join(track_pcms)
    total_samples = len(full_pcm) // 4
    pre_s = int(stride_samples)
    suf_s = int(stride_samples) + (total_samples % int(stride_samples))

    disc_crc = f"{zlib.crc32(full_pcm[pre_s * 4 : (total_samples - suf_s) * 4]) & 0xFFFFFFFF:08X}"
    track_crcs = []
    cur_sample = 0
    n_tracks = len(sector_counts)
    for idx, sectors in enumerate(sector_counts):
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
        "id": "cd-7zlaf-fixture",
        "crc32": disc_crc,
        "confidence": 37,
        "track_crcs": track_crcs,
        "has_parity": "https://db.cuetools.net/parity/cd-7zlaf-fixture",
        "parity_url": "https://db.cuetools.net/parity/cd-7zlaf-fixture",
        "parity_bytes_inline": b"",
        "npar": npar,
        "stride": stride_samples,
        "syndrome_b64": syndrome_b64,
    }
    return track_pcms, entry, parity_bytes


class CdRip7zlafServiceTests(unittest.TestCase):
    def setUp(self):
        self.tempdir = tempfile.TemporaryDirectory()
        self.addCleanup(self.tempdir.cleanup)
        self.root = Path(self.tempdir.name)
        self.core = classic_core()
        self.cancel = Cancellation()
        self.art_png = _make_cover_png()

    def _assert_no_staging_leftovers(self, folder: Path) -> None:
        if not folder.exists():
            return
        leftovers = [p.name for p in folder.iterdir() if p.name.startswith(".7zlaf-")]
        self.assertEqual(leftovers, [], f"Leftover staging entries in {folder}: {leftovers}")

    def _assert_7zlaf_matches(
        self,
        path: Path,
        expected_pcm: bytes,
        expected_tags: dict[str, str],
        expected_art: bytes = b"",
    ) -> None:
        self.assertTrue(path.is_file(), f"Missing .7ZLAF file: {path}")
        # 1) Legacy classic decoder verification
        legacy_meta, legacy_pcm = self.core.decode_7zlaf(str(path))
        self.assertEqual(
            (legacy_meta["channels"], legacy_meta["sample_width"], legacy_meta["sample_rate"]),
            (2, 2, 44100),
        )
        self.assertEqual(legacy_pcm, expected_pcm)
        self.assertEqual(hashlib.sha256(legacy_pcm).digest(), hashlib.sha256(expected_pcm).digest())
        for k, v in expected_tags.items():
            self.assertEqual(legacy_meta["tags"].get(k), v)
        # 2) Preview player decode_track + v5 header metadata verification
        play_meta, play_pcm = decode_track(path, self.cancel, lambda _m: None)
        self.assertEqual(play_pcm, expected_pcm)
        hdr_tags, hdr_art = read_v5_metadata(path, self.cancel, lambda _m: None)
        for k, v in expected_tags.items():
            self.assertEqual(hdr_tags.get(k), v)
            self.assertEqual(play_meta["tags"].get(k), v)
        if expected_art:
            self.assertTrue(legacy_meta["art_bytes"])
            self.assertTrue(hdr_art)
            with PIL.Image.open(io.BytesIO(expected_art)) as src_im, PIL.Image.open(io.BytesIO(hdr_art)) as out_im:
                self.assertEqual(src_im.convert("RGBA").size, out_im.convert("RGBA").size)
                self.assertEqual(src_im.convert("RGBA").tobytes(), out_im.convert("RGBA").tobytes())
        else:
            self.assertEqual(hdr_art, b"")
            self.assertFalse(legacy_meta.get("art_bytes"))

    def test_format_helpers_keep_wav_default_and_fail_closed_on_unknown_format(self):
        self.assertEqual(DEFAULT_CD_RIP_FORMAT, "wav")
        self.assertEqual(normalize_cd_rip_format(None), CD_RIP_FORMAT_WAV)
        self.assertEqual(normalize_cd_rip_format("WAV"), CD_RIP_FORMAT_WAV)
        self.assertEqual(normalize_cd_rip_format(".7ZLAF"), CD_RIP_FORMAT_7ZLAF)
        self.assertEqual(cd_rip_output_filename(3), "Track 03.wav")
        self.assertEqual(cd_rip_output_filename(3, CD_RIP_FORMAT_7ZLAF), "Track 03.7ZLAF")
        with self.assertRaisesRegex(ValueError, "Unknown CD rip output format"):
            normalize_cd_rip_format("flac")

    def test_non_ctdb_wav_default_and_7zlaf_backends_metadata_artwork_and_legacy_decode(self):
        pcms = _make_fake_cd_track_pcms((4, 3))
        tracks = [
            {"track": 1, "start_lba": 0, "sectors": 4, "duration": 4 / 75},
            {"track": 2, "start_lba": 4, "sectors": 3, "duration": 3 / 75},
        ]
        toc = {"device": "fake-cd0", "leadout_lba": 7, "tracks": tracks}
        disc_meta = {
            "artist": "Optical Ensemble",
            "album": "Red Book Sessions",
            "year": "2026",
            "source": "MusicBrainz",
            "tracks": [{"title": "Laser Prelude"}, {"title": "Subcode Finale"}],
        }

        def fake_rip(_device, track_info, wav_out, *_args, **_kwargs):
            idx = int(track_info["track"]) - 1
            _write_stereo_cd_wav(Path(wav_out), pcms[idx])
            return {"crc32": f"0000000{idx + 1}", "engine": "fake-cd", "retries": 0}

        # Default WAV rip remains unchanged
        wav_dir = self.root / "wav-default"
        with patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip):
            wav_summary = rip_tracks(toc, tracks, wav_dir, self.cancel, lambda _m: None, artwork=self.art_png, save_log=True)
        self.assertIn("Ripped 2 tracks to WAV", wav_summary)
        self.assertTrue((wav_dir / "Track 01.wav").is_file())
        self.assertTrue((wav_dir / "Track 02.wav").is_file())
        with wave.open(str(wav_dir / "Track 01.wav"), "rb") as wf:
            self.assertEqual(wf.readframes(4 * 588), pcms[0])
        self._assert_no_staging_leftovers(wav_dir)

        # .7ZLAF rip across classic, low_end, and low_end_parallel backends
        backend_cases = [(ENCODER_BACKEND_CLASSIC, "Fast"), (ENCODER_BACKEND_LOW_END, "Aggressive")]
        parallel_backend = getattr(media_services, "ENCODER_BACKEND_LOW_END_PARALLEL", None)
        if parallel_backend:
            backend_cases.append((parallel_backend, "Balanced"))
        for backend, profile in backend_cases:
            out_dir = self.root / f"z7-{backend}-{profile.lower()}"
            with patch("media_services.disc_presence", return_value="ready"), \
                 patch.object(self.core, "read_cd_toc", return_value=toc), \
                 patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip):
                summary = rip_tracks(
                    toc,
                    tracks,
                    out_dir,
                    self.cancel,
                    lambda _m: None,
                    save_log=True,
                    artwork=self.art_png,
                    output_format=CD_RIP_FORMAT_7ZLAF,
                    profile=profile,
                    encoder_backend=backend,
                    metadata=disc_meta,
                )
            self.assertIn("Ripped 2 tracks to .7ZLAF", summary)
            self.assertFalse((out_dir / "Track 01.wav").exists())
            self._assert_7zlaf_matches(
                out_dir / "01 - Laser Prelude.7ZLAF",
                pcms[0],
                {
                    "title": "Laser Prelude",
                    "artist": "Optical Ensemble",
                    "album": "Red Book Sessions",
                    "year": "2026",
                    "tracknumber": "01/02",
                },
                expected_art=self.art_png,
            )
            self._assert_7zlaf_matches(
                out_dir / "02 - Subcode Finale.7ZLAF",
                pcms[1],
                {
                    "title": "Subcode Finale",
                    "artist": "Optical Ensemble",
                    "album": "Red Book Sessions",
                    "year": "2026",
                    "tracknumber": "02/02",
                },
                expected_art=self.art_png,
            )
            log_text = (out_dir / "rip_log.txt").read_text(encoding="utf-8")
            self.assertIn(".7ZLAF v5 rip", log_text)
            self.assertIn("01 - Laser Prelude.7ZLAF", log_text)
            self._assert_no_staging_leftovers(out_dir)

    def test_future_backend_dispatches_via_normalize_backend_and_convert_track(self):
        pcms = _make_fake_cd_track_pcms((2,))
        tracks = [{"track": 1, "start_lba": 0, "sectors": 2}]
        toc = {"device": "fake-cd0", "leadout_lba": 2, "tracks": tracks}
        future_id = "v6_synthetic_future"
        future_spec = EncoderBackendSpec(
            id=future_id,
            label="Parallel low-end v5 (test)",
            short_label="Parallel low-end v5",
            description="Synthetic parallel backend spec for forward-dispatch verification.",
            max_workers=2,
            max_dict_bytes=8 * 1024 * 1024,
            uses_multiprocessing=False,
        )
        seen_backends: list[str] = []

        def fake_parallel_encode(core_mod, src, dst, prof, *, tags=None, art_bytes=b"", progress_cb=None, cancel_check=None, backend=ENCODER_BACKEND_LOW_END):
            seen_backends.append(backend)
            return encode_audio_to_7zlaf_v5_low_end(
                core_mod,
                src,
                dst,
                prof,
                tags=tags,
                art_bytes=art_bytes,
                progress_cb=progress_cb,
                cancel_check=cancel_check,
            )

        def fake_rip(_device, _info, wav_out, *_args, **_kwargs):
            _write_stereo_cd_wav(Path(wav_out), pcms[0])
            return {"crc32": "abcd1234", "engine": "fake-cd", "retries": 0}

        out_dir = self.root / "future-backend"
        with patch.dict(ENCODER_BACKENDS_BY_ID, {future_id: future_spec}), \
             patch("media_services.encode_audio_to_7zlaf_v5_low_end", new=fake_parallel_encode), \
             patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip):
            summary = rip_tracks(
                toc,
                tracks,
                out_dir,
                self.cancel,
                lambda _m: None,
                output_format=CD_RIP_FORMAT_7ZLAF,
                profile="Fast",
                encoder_backend=future_id,
            )
        self.assertEqual(seen_backends, [future_id])
        self.assertIn("Parallel low-end v5", summary)
        self._assert_7zlaf_matches(
            out_dir / "Track 01.7ZLAF",
            pcms[0],
            {"title": "Track 01", "tracknumber": "01/01"},
        )

        # Unknown backend fails closed before touching optical hardware
        with patch.object(self.core, "rip_cd_track_to_wav") as untouched_rip:
            with self.assertRaisesRegex(ValueError, "Unknown encoder backend"):
                rip_tracks(
                    toc,
                    tracks,
                    self.root / "bad-backend",
                    self.cancel,
                    lambda _m: None,
                    output_format=CD_RIP_FORMAT_7ZLAF,
                    encoder_backend="nonexistent_backend",
                )
            untouched_rip.assert_not_called()

    def test_ctdb_whole_disc_verified_and_rs_repaired_7zlaf_branches(self):
        track_pcms, entry, parity_bytes = _build_ctdb_fixture(self.core, (10, 10), npar=8, stride_samples=2940)
        ctdb_data = {"entries": [entry], "total_confidence": 37}
        tracks = [
            {"track": 1, "start_lba": 150, "sectors": 10},
            {"track": 2, "start_lba": 160, "sectors": 10},
        ]
        toc = {"device": "ctdb-cd", "leadout_lba": 170, "ctdb_toc": "150:160:170", "tracks": tracks}
        disc_meta = {
            "artist": "Parity Quartet",
            "album": "Syndrome Recovery",
            "year": "2025",
            "tracks": [{"title": "Clean Stride"}, {"title": "Recovered Sector"}],
        }

        # Branch A: Clean whole-disc CTDB verified -> .7ZLAF
        def clean_rip(_dev, info, wav_out, *_a, **_kw):
            _write_stereo_cd_wav(Path(wav_out), track_pcms[int(info["track"]) - 1])
            return {"crc32": "11112222", "engine": "mock-cd", "retries": 0}

        verified_dir = self.root / "ctdb-verified-7zlaf"
        with patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "rip_cd_track_to_wav", side_effect=clean_rip), \
             patch.object(self.core, "query_ctdb", return_value=ctdb_data):
            ver_summary = rip_tracks(
                toc,
                tracks,
                verified_dir,
                self.cancel,
                lambda _m: None,
                save_log=True,
                artwork=self.art_png,
                use_ctdb=True,
                output_format=CD_RIP_FORMAT_7ZLAF,
                profile="Fast",
                encoder_backend=ENCODER_BACKEND_LOW_END,
                metadata=disc_meta,
            )
        self.assertIn("Ripped 2 tracks to .7ZLAF", ver_summary)
        self.assertIn("CTDB Verified", ver_summary)
        self._assert_7zlaf_matches(
            verified_dir / "01 - Clean Stride.7ZLAF",
            track_pcms[0],
            {"title": "Clean Stride", "artist": "Parity Quartet", "album": "Syndrome Recovery", "year": "2025", "tracknumber": "01/02"},
            expected_art=self.art_png,
        )
        self._assert_7zlaf_matches(
            verified_dir / "02 - Recovered Sector.7ZLAF",
            track_pcms[1],
            {"title": "Recovered Sector", "artist": "Parity Quartet", "album": "Syndrome Recovery", "year": "2025", "tracknumber": "02/02"},
            expected_art=self.art_png,
        )
        self._assert_no_staging_leftovers(verified_dir)

        # Branch B: Damaged sectors in BOTH tracks -> CTDB GF(2^16) RS repair -> post-repair CTDB verify -> .7ZLAF
        corrupt_t1 = bytearray(track_pcms[0])
        for i in range(8 * 2352, 9 * 2352):
            corrupt_t1[i] ^= 0xA7
        corrupt_t2 = bytearray(track_pcms[1])
        for i in range(2 * 2352, 3 * 2352):
            corrupt_t2[i] ^= 0x5C

        def damaged_rip(_dev, info, wav_out, *_a, **_kw):
            if int(info["track"]) == 1:
                _write_stereo_cd_wav(Path(wav_out), bytes(corrupt_t1))
                return {"crc32": "bad00001", "engine": "mock-cd", "retries": 3, "bad_lbas": [158], "c2_unresolved": 1}
            _write_stereo_cd_wav(Path(wav_out), bytes(corrupt_t2))
            return {"crc32": "bad00002", "engine": "mock-cd", "retries": 2, "bad_lbas": [162], "c2_unresolved": 1}

        repaired_dir = self.root / "ctdb-repaired-7zlaf"
        with patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "rip_cd_track_to_wav", side_effect=damaged_rip), \
             patch.object(self.core, "query_ctdb", return_value=ctdb_data), \
             patch.object(self.core, "http_get_bytes", return_value=parity_bytes):
            rep_summary = rip_tracks(
                toc,
                tracks,
                repaired_dir,
                self.cancel,
                lambda _m: None,
                save_log=True,
                artwork=self.art_png,
                use_ctdb=True,
                output_format=CD_RIP_FORMAT_7ZLAF,
                profile="Fast",
                encoder_backend=ENCODER_BACKEND_CLASSIC,
                metadata=disc_meta,
            )
        self.assertIn("CTDB Repaired & Verified", rep_summary)
        self._assert_7zlaf_matches(
            repaired_dir / "01 - Clean Stride.7ZLAF",
            track_pcms[0],
            {"title": "Clean Stride", "artist": "Parity Quartet", "album": "Syndrome Recovery", "year": "2025", "tracknumber": "01/02"},
            expected_art=self.art_png,
        )
        self._assert_7zlaf_matches(
            repaired_dir / "02 - Recovered Sector.7ZLAF",
            track_pcms[1],
            {"title": "Recovered Sector", "artist": "Parity Quartet", "album": "Syndrome Recovery", "year": "2025", "tracknumber": "02/02"},
            expected_art=self.art_png,
        )
        rep_log = (repaired_dir / "rip_log.txt").read_text(encoding="utf-8")
        self.assertIn("Secure whole-disc .7ZLAF v5 rip", rep_log)
        self.assertIn("01 - Clean Stride.7ZLAF", rep_log)
        self._assert_no_staging_leftovers(repaired_dir)

    def test_no_overwrite_corrupt_artwork_pcm_verification_failure_and_cancellation_cleanup(self):
        pcms = _make_fake_cd_track_pcms((3, 3))
        tracks = [
            {"track": 1, "start_lba": 0, "sectors": 3},
            {"track": 2, "start_lba": 3, "sectors": 3},
        ]
        toc = {"device": "fake-cd0", "leadout_lba": 6, "ctdb_toc": "0:3:6", "tracks": tracks}

        def fake_rip(_dev, info, wav_out, *_a, **_kw):
            _write_stereo_cd_wav(Path(wav_out), pcms[int(info["track"]) - 1])
            return {"crc32": "12345678", "engine": "fake-cd", "retries": 0}

        # 1) No-overwrite protection preserves existing .7ZLAF bytes
        existing_dir = self.root / "no-overwrite"
        existing_dir.mkdir()
        sentinel = existing_dir / "Track 01.7ZLAF"
        sentinel.write_bytes(b"SENTINEL-DO-NOT-TOUCH")
        with patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip) as rip_mock:
            with self.assertRaises(FileExistsError):
                rip_tracks(toc, [tracks[0]], existing_dir, self.cancel, lambda _m: None, output_format=CD_RIP_FORMAT_7ZLAF)
            rip_mock.assert_not_called()
        self.assertEqual(sentinel.read_bytes(), b"SENTINEL-DO-NOT-TOUCH")

        # 2) Corrupt artwork bytes fail closed without publishing .7ZLAF
        bad_art_dir = self.root / "bad-art"
        with patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip):
            with self.assertRaises(OSError):
                rip_tracks(
                    toc,
                    [tracks[0]],
                    bad_art_dir,
                    self.cancel,
                    lambda _m: None,
                    artwork=b"corrupt-not-an-image",
                    output_format=CD_RIP_FORMAT_7ZLAF,
                )
        self.assertFalse((bad_art_dir / "Track 01.7ZLAF").exists())
        self._assert_no_staging_leftovers(bad_art_dir)

        # 3) Exact PCM verification gate rejects tampered encoded audio before publishing
        tamper_dir = self.root / "tampered-encode"
        real_decode = self.core.decode_7zlaf

        def tampered_decode(path):
            meta, pcm = real_decode(path)
            bad = bytearray(pcm)
            bad[0] ^= 0xFF
            return meta, bytes(bad)

        with patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip), \
             patch.object(self.core, "decode_7zlaf", side_effect=tampered_decode):
            with self.assertRaisesRegex(RuntimeError, r"SHA-256|Lossless.*verification failed"):
                rip_tracks(toc, [tracks[0]], tamper_dir, self.cancel, lambda _m: None, output_format=CD_RIP_FORMAT_7ZLAF)
        self.assertFalse((tamper_dir / "Track 01.7ZLAF").exists())
        self._assert_no_staging_leftovers(tamper_dir)

        # 4) Non-CTDB cancellation during track 2 encode retains completed Track 01.7ZLAF and cleans staging
        cancel_non_ctdb = Cancellation()
        partial_dir = self.root / "cancel-non-ctdb"
        real_convert = media_services.convert_track
        encode_calls = 0

        def cancel_on_second_encode(*args, **kwargs):
            nonlocal encode_calls
            encode_calls += 1
            if encode_calls == 2:
                cancel_non_ctdb.cancel()
            return real_convert(*args, **kwargs)

        with patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip), \
             patch("media_services.convert_track", side_effect=cancel_on_second_encode):
            with self.assertRaises(OperationCancelled):
                rip_tracks(toc, tracks, partial_dir, cancel_non_ctdb, lambda _m: None, output_format=CD_RIP_FORMAT_7ZLAF)
        self.assertTrue((partial_dir / "Track 01.7ZLAF").is_file())
        self.assertFalse((partial_dir / "Track 02.7ZLAF").exists())
        self._assert_no_staging_leftovers(partial_dir)

        # 5) Whole-disc CTDB cancellation during track 2 encode publishes nothing and cleans staging
        cancel_ctdb = Cancellation()
        ctdb_cancel_dir = self.root / "cancel-ctdb"
        ctdb_encode_calls = 0

        def cancel_ctdb_second_encode(*args, **kwargs):
            nonlocal ctdb_encode_calls
            ctdb_encode_calls += 1
            if ctdb_encode_calls == 2:
                cancel_ctdb.cancel()
            return real_convert(*args, **kwargs)

        with patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip), \
             patch.object(self.core, "query_ctdb", return_value={"entries": [], "total_confidence": 1}), \
             patch.object(self.core, "ctdb_verify_disc", return_value={"verified": True, "offset": 0, "status": "CTDB Verified (1/1)"}), \
             patch("media_services.convert_track", side_effect=cancel_ctdb_second_encode):
            with self.assertRaises(OperationCancelled):
                rip_tracks(
                    toc,
                    tracks,
                    ctdb_cancel_dir,
                    cancel_ctdb,
                    lambda _m: None,
                    use_ctdb=True,
                    output_format=CD_RIP_FORMAT_7ZLAF,
                )
        self.assertEqual(list(ctdb_cancel_dir.iterdir()), [])

    def test_cd_read_modes_fast_vs_secure_read_counts_short_read_and_cancel(self):
        track_sectors = 192
        pcms = _make_fake_cd_track_pcms((track_sectors,))
        track_pcm = pcms[0]
        tracks = [{"track": 1, "start_lba": 150, "end_lba": 150 + track_sectors, "sectors": track_sectors, "duration": 3}]
        toc = {"device": "fake-cd-mode0", "leadout_lba": 150 + track_sectors, "ctdb_toc": f"150:{150 + track_sectors}", "tracks": tracks}

        read_calls: list[tuple[int, int]] = []

        def fake_read_raw(_fd, lba: int, count: int) -> bytes:
            read_calls.append((int(lba), int(count)))
            rel_start = (int(lba) - 150) * 2352
            rel_end = rel_start + int(count) * 2352
            return track_pcm[rel_start:rel_end]

        def fake_read_c2(_fd, lba: int, count: int, _c2_cfg):
            read_calls.append((int(lba), int(count)))
            rel_start = (int(lba) - 150) * 2352
            rel_end = rel_start + int(count) * 2352
            chunk = track_pcm[rel_start:rel_end]
            return [(chunk[i * 2352 : (i + 1) * 2352], b"\x00" * 294) for i in range(int(count))]

        def enter_fake_drive(stack: ExitStack, *, raw_fn=fake_read_raw, c2_fn=fake_read_c2):
            stack.enter_context(patch.object(self.core, "CDPARANOIA_BIN", None))
            stack.enter_context(patch.object(self.core, "ICEDAX_BIN", None))
            stack.enter_context(patch.object(self.core, "_defeat_drive_cache", lambda *_a, **_kw: None))
            stack.enter_context(patch.object(self.core, "_read_sectors_raw", side_effect=raw_fn))
            stack.enter_context(patch.object(self.core, "_read_sectors_sgio_c2", side_effect=c2_fn))
            if os.name == "nt":
                stack.enter_context(patch.object(self.core, "_win_cd_open", return_value=999))
                stack.enter_context(patch.object(self.core, "_win_cd_close", lambda _fd: None))
            else:
                real_os_open = os.open
                real_os_close = os.close

                def fake_os_open(path, flags, *args, **kwargs):
                    if os.fspath(path) == toc["device"]:
                        return 999
                    return real_os_open(path, flags, *args, **kwargs)

                def fake_os_close(fd):
                    if fd == 999:
                        return None
                    return real_os_close(fd)

                stack.enter_context(patch("os.open", side_effect=fake_os_open))
                stack.enter_context(patch("os.close", side_effect=fake_os_close))

        def run_mode_rip(out_subdir: str, *, read_mode: str, output_format: str, use_c2: bool = False, use_ctdb: bool = False):
            read_calls.clear()
            out_dir = self.root / out_subdir
            progress_msgs: list[str] = []

            with ExitStack() as stack:
                enter_fake_drive(stack)
                if use_c2:
                    stack.enter_context(
                        patch.object(
                            self.core,
                            "probe_drive_c2_support",
                            return_value={"supported": True, "mode_label": "C2", "detail": "ok"},
                        )
                    )
                if use_ctdb:
                    stack.enter_context(patch.object(self.core, "query_ctdb", return_value={"entries": [], "total_confidence": 2}))
                    stack.enter_context(
                        patch.object(
                            self.core,
                            "ctdb_verify_disc",
                            return_value={"verified": True, "offset": 0, "status": "CTDB Verified (2/2)"},
                        )
                    )
                summary = rip_tracks(
                    toc,
                    tracks,
                    out_dir,
                    Cancellation(),
                    progress_msgs.append,
                    use_c2=use_c2,
                    use_ctdb=use_ctdb,
                    output_format=output_format,
                    read_mode=read_mode,
                )
                progress_msgs.append(summary)
            paths = sorted(p for p in out_dir.iterdir() if p.is_file() and p.name != "rip_log.txt")
            total_sectors_read = sum(cnt for _lba, cnt in read_calls)
            return paths, total_sectors_read, list(read_calls), progress_msgs

        # 1) Default Secure vs Fast / Burst sector read counts across WAV and .7ZLAF
        wav_sec_paths, wav_sec_sectors, _, wav_sec_msgs = run_mode_rip(
            "mode-wav-secure", read_mode=CD_READ_MODE_SECURE, output_format=CD_RIP_FORMAT_WAV
        )
        wav_fast_paths, wav_fast_sectors, _, wav_fast_msgs = run_mode_rip(
            "mode-wav-fast", read_mode=CD_READ_MODE_FAST, output_format=CD_RIP_FORMAT_WAV
        )
        laf_sec_paths, laf_sec_sectors, _, _ = run_mode_rip(
            "mode-7z-secure", read_mode=CD_READ_MODE_SECURE, output_format=CD_RIP_FORMAT_7ZLAF
        )
        laf_fast_paths, laf_fast_sectors, _, laf_fast_msgs = run_mode_rip(
            "mode-7z-fast", read_mode=CD_READ_MODE_FAST, output_format=CD_RIP_FORMAT_7ZLAF
        )

        # Fast / Burst reads every sector once (1x == 192 sectors); Secure reads >= 2x (double-read + boundary overlap)
        self.assertEqual(wav_fast_sectors, track_sectors)
        self.assertEqual(laf_fast_sectors, track_sectors)
        self.assertGreaterEqual(wav_sec_sectors, track_sectors * 2)
        self.assertGreaterEqual(laf_sec_sectors, track_sectors * 2)
        self.assertTrue(any("not verified" in m.lower() for m in wav_fast_msgs))
        self.assertTrue(any("not verified" in m.lower() for m in laf_fast_msgs))
        self.assertFalse(any("read is not verified" in m.lower() for m in wav_sec_msgs))

        # Both WAV and .7ZLAF outputs from Fast mode preserve exact bit-for-bit PCM (no concealment / no skipped .7ZLAF SHA-256 check)
        with wave.open(str(wav_sec_paths[0]), "rb") as w_sec, wave.open(str(wav_fast_paths[0]), "rb") as w_fast:
            self.assertEqual(w_sec.readframes(w_sec.getnframes()), track_pcm)
            self.assertEqual(w_fast.readframes(w_fast.getnframes()), track_pcm)
        _, decoded_sec = self.core.decode_7zlaf(str(laf_sec_paths[0]))
        _, decoded_fast = self.core.decode_7zlaf(str(laf_fast_paths[0]))
        self.assertEqual(decoded_sec, track_pcm)
        self.assertEqual(decoded_fast, track_pcm)

        # 2) Independent C2 and CTDB toggles still work alongside Fast mode without silent override
        c2_ctdb_paths, c2_ctdb_sectors, _, c2_ctdb_msgs = run_mode_rip(
            "mode-7z-fast-c2-ctdb",
            read_mode=CD_READ_MODE_FAST,
            output_format=CD_RIP_FORMAT_7ZLAF,
            use_c2=True,
            use_ctdb=True,
        )
        self.assertEqual(c2_ctdb_sectors, track_sectors)
        self.assertTrue(any("CTDB Verified" in m for m in c2_ctdb_msgs))
        _, decoded_c2_ctdb = self.core.decode_7zlaf(str(c2_ctdb_paths[0]))
        self.assertEqual(decoded_c2_ctdb, track_pcm)

        # 3) Fast mode STILL fails closed on short/truncated reads (never pads or conceals missing audio)
        def short_read_sectors(_fd, _lba: int, count: int) -> bytes:
            return b"\x00" * ((int(count) - 1) * 2352)

        short_dir = self.root / "mode-fast-short-read"
        with ExitStack() as stack:
            enter_fake_drive(stack, raw_fn=short_read_sectors)
            with self.assertRaises((OSError, RuntimeError)):
                rip_tracks(
                    toc,
                    tracks,
                    short_dir,
                    Cancellation(),
                    lambda _m: None,
                    output_format=CD_RIP_FORMAT_7ZLAF,
                    read_mode=CD_READ_MODE_FAST,
                )
        self.assertEqual(list(short_dir.iterdir()), [])

        # 4) Fast mode cancellation mid-track cleans up staging and publishes nothing
        cancel_fast = Cancellation()
        fast_block_calls = 0

        def cancel_after_first_block(fd, lba: int, count: int) -> bytes:
            nonlocal fast_block_calls
            fast_block_calls += 1
            data = fake_read_raw(fd, lba, count)
            if fast_block_calls >= 2:
                cancel_fast.cancel()
            return data

        cancel_fast_dir = self.root / "mode-fast-cancel"
        with ExitStack() as stack:
            enter_fake_drive(stack, raw_fn=cancel_after_first_block)
            with self.assertRaises(OperationCancelled):
                rip_tracks(
                    toc,
                    tracks,
                    cancel_fast_dir,
                    cancel_fast,
                    lambda _m: None,
                    output_format=CD_RIP_FORMAT_7ZLAF,
                    read_mode=CD_READ_MODE_FAST,
                )
        self.assertEqual(list(cancel_fast_dir.iterdir()), [])

    def test_c2_rejection_actionable_diagnostics_and_direct_cd_real_c2_tuple_list_handling(self):
        toc = {"device": "usb-bridge-cd", "leadout_lba": 10, "tracks": [{"track": 1, "start_lba": 150, "sectors": 2}]}

        # 1) SCSI sense 3/11/05 uncorrectable / incompatible C2 probe fails closed with actionable guidance
        with patch("media_services.sys.platform", "linux"), \
             patch.object(
                 self.core,
                 "probe_drive_c2_support",
                 return_value={"supported": False, "detail": "SG_IO READ CD failed LBA=150 sense=3/11/05"},
             ), \
             patch.object(self.core, "rip_cd_track_to_wav") as rip_mock:
            with self.assertRaises(RuntimeError) as ctx:
                rip_tracks(toc, toc["tracks"], self.root / "c2-31105", self.cancel, lambda _m: None, use_c2=True)
            rip_mock.assert_not_called()
        msg_31105 = str(ctx.exception)
        self.assertIn("C2 pointer reads unavailable", msg_31105)
        self.assertIn("sense=3/11/05", msg_31105)
        self.assertIn("no silent fallback", msg_31105.lower())
        self.assertIn("Settings > CD ripper", msg_31105)

        # 2) USB bridge sense 5/24/00 illegal CDB rejection in open_direct_cd_track
        item = CDTrackItem(
            device="usb-bridge-cd",
            track_number=1,
            start_lba=150,
            sectors=2,
            duration=2 / 75,
            leadout_lba=152,
            disc_signature=("usb-bridge-cd", 152, ((1, 150, 2),)),
            title="Track 01",
        )
        with patch("media_services.sys.platform", "win32"), \
             patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value={"device": "usb-bridge-cd", "leadout_lba": 152, "tracks": [{"track": 1, "start_lba": 150, "sectors": 2}]}), \
             patch.object(
                 self.core,
                 "probe_drive_c2_support",
                 return_value={"supported": False, "detail": "Win32 SPTD READ CD C2 rejected (sense=5/24/00)"},
             ):
            with self.assertRaises(RuntimeError) as direct_ctx:
                open_direct_cd_track(item, self.cancel, lambda _m: None, use_c2=True)
        direct_msg = str(direct_ctx.exception)
        self.assertIn("Direct CD C2 reads unavailable", direct_msg)
        self.assertIn("Settings > CD ripper", direct_msg)
        self.assertIn("no silent fallback", direct_msg.lower())

        # 3) DirectCdPcmSource handles classic_core._read_sectors_sgio_c2 real list[(audio_2352, c2_294)] return format
        sector_pcms = [bytes(((i + s) & 0xFF) for i in range(2352)) for s in range(4)]

        def real_style_c2_ok(_handle, lba, count, _cfg):
            rel = lba - 150
            return [(sector_pcms[rel + idx], b"\x00" * 294) for idx in range(count)]

        src_ok = DirectCdPcmSource("usb-bridge-cd", 150, 4, use_c2=True, c2_cfg={"supported": True})
        try:
            with patch("media_services.sys.platform", "win32"), \
                 patch.object(self.core, "_win_cd_open", return_value=77, create=True), \
                 patch.object(self.core, "_win_cd_close", create=True), \
                 patch.object(self.core, "_read_sectors_sgio_c2", side_effect=real_style_c2_ok):
                src_ok.start()
                pos, frames, next_pos, ended = src_ok.read_window(0, 4 * 588, loop_track=False)
                self.assertEqual(pos, 0)
                self.assertEqual(next_pos, 4 * 588)
                self.assertTrue(ended)
                self.assertEqual(frames.tobytes(), b"".join(sector_pcms))
        finally:
            with patch("media_services.sys.platform", "win32"), \
                 patch.object(self.core, "_win_cd_close", create=True):
                src_ok.close()

        # 4) DirectCdPcmSource fails closed without concealment when C2 read raises SCSI sense 3/11/05 OSError
        def c2_sense_31105(_handle, lba, _count, _cfg):
            raise OSError(f"SG_IO READ CD failed LBA={lba} sense=3/11/05")

        src_err = DirectCdPcmSource("usb-bridge-cd", 150, 2, use_c2=True, c2_cfg={"supported": True})
        try:
            with patch("media_services.sys.platform", "win32"), \
                 patch.object(self.core, "_win_cd_open", return_value=78, create=True), \
                 patch.object(self.core, "_win_cd_close", create=True), \
                 patch.object(self.core, "_read_sectors_sgio_c2", side_effect=c2_sense_31105):
                with self.assertRaises(RuntimeError) as read_err:
                    src_err.start()
            self.assertIn("Unrecoverable CD C2/read error at LBA 150", str(read_err.exception))
            self.assertIn("sense=3/11/05", str(read_err.exception))
            self.assertIn("Settings > CD ripper", str(read_err.exception))
        finally:
            with patch("media_services.sys.platform", "win32"), \
                 patch.object(self.core, "_win_cd_close", create=True):
                src_err.close()

    def test_search_online_metadata_surfaces_partial_provider_warnings_propagates_cancel_and_unexpected_errors(self):
        import xml.etree.ElementTree as ET
        from media_services import search_online_metadata

        toc = {
            "device": "fake-cd0",
            "leadout_lba": 10,
            "ctdb_toc": "0:10",
            "tracks": [{"track": 1, "start_lba": 0, "sectors": 10, "duration": 1}],
        }

        # 1) Partial provider failure in cd_all surfaces progress warnings while returning surviving hits
        progress_log: list[str] = []
        itunes_hits = [{"source": "iTunes", "artist": "Surviving Artist", "album": "Surviving Album", "year": "2024", "art_urls": []}]
        with patch.object(self.core, "_musicbrainz_cd_lookup_direct", side_effect=OSError("MB 503"), create=True), \
             patch.object(self.core, "_ctdb_cd_metadata_lookup", side_effect=ET.ParseError("malformed xml"), create=True), \
             patch.object(self.core, "_gnudb_cd_lookup", return_value=None, create=True), \
             patch.object(self.core, "search_itunes_online", return_value=itunes_hits):
            results = search_online_metadata(
                "Surviving",
                mode="cd",
                provider="all",
                toc=toc,
                cancellation=Cancellation(),
                progress=progress_log.append,
            )
        self.assertEqual(len(results), 1)
        self.assertEqual(results[0]["album"], "Surviving Album")
        self.assertTrue(any("Warning: MusicBrainz DiscID lookup failed: MB 503" in m for m in progress_log))
        self.assertTrue(any("Warning: CUETools DB lookup failed: malformed xml" in m for m in progress_log))
        self.assertTrue(any("partial online metadata provider failure" in m for m in progress_log))

        # 2) Total provider failure in cd_all raises RuntimeError summarizing failures instead of discarding them
        with patch.object(self.core, "_musicbrainz_cd_lookup_direct", side_effect=OSError("MB timeout"), create=True), \
             patch.object(self.core, "_ctdb_cd_metadata_lookup", side_effect=ET.ParseError("bad xml"), create=True), \
             patch.object(self.core, "_gnudb_cd_lookup", side_effect=ValueError("bad cddb"), create=True), \
             patch.object(self.core, "search_itunes_online", side_effect=OSError("iTunes TLS error")):
            with self.assertRaisesRegex(RuntimeError, r"CD metadata search failed.*MB timeout.*bad xml.*iTunes TLS error"):
                search_online_metadata("Anything", mode="cd", provider="all", toc=toc, cancellation=Cancellation())

        # 3) OperationCancelled inside a CD provider is never caught and propagates directly
        cancel_tok = Cancellation()

        def cancel_inside_mb(*_a, **_kw):
            cancel_tok.cancel()
            cancel_tok.check()

        with patch.object(self.core, "_musicbrainz_cd_lookup_direct", side_effect=cancel_inside_mb, create=True):
            with self.assertRaises(OperationCancelled):
                search_online_metadata("Query", mode="cd", provider="all", toc=toc, cancellation=cancel_tok)

        # 4) Unexpected non-provider programming errors (e.g. TypeError) are not swallowed
        with patch.object(self.core, "_musicbrainz_cd_lookup_direct", side_effect=TypeError("unexpected bug"), create=True):
            with self.assertRaises(TypeError):
                search_online_metadata("Query", mode="cd", provider="cd_sources", toc=toc, cancellation=Cancellation())


class CdRip7zlafUiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.app = QApplication.instance() or QApplication([])

    def setUp(self):
        self.tempdir = tempfile.TemporaryDirectory()
        self.addCleanup(self.tempdir.cleanup)
        self.root = Path(self.tempdir.name)
        self.settings = QSettings(str(self.root / "preview.ini"), QSettings.Format.IniFormat)
        self.core = classic_core()
        self.errors: list[str] = []
        self.art_png = _make_cover_png(color=(190, 60, 90))

        class _SilentOutput:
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

        for stream_attr in ("PulseOutputStream", "DirectAlsaOutputStream"):
            p = patch.object(self.core, stream_attr, _SilentOutput, create=True)
            p.start()
            self.addCleanup(p.stop)
        if getattr(self.core, "sd", None) is not None:
            p_sd = patch.object(self.core.sd, "OutputStream", _SilentOutput)
            p_sd.start()
            self.addCleanup(p_sd.stop)

        p_audio_mon = patch("qt_preview.AudioDeviceMonitor.start")
        p_audio_mon.start()
        self.addCleanup(p_audio_mon.stop)
        with patch("media_pages.LinuxPlaybackSettings.refresh_devices", lambda self: None):
            self.window = PreviewWindow(self.settings)
        self.window.disc_page.monitor_timer.stop()
        self.window.show_message = lambda *_a, **_kw: QMessageBox.StandardButton.Ok
        self.window.media.error.connect(self.errors.append)
        self.addCleanup(self._cleanup_window)

    def _cleanup_window(self):
        self.window.media.shutdown()
        self.window.close()

    def _wait_jobs(self):
        deadline = time.monotonic() + 20.0
        while time.monotonic() < deadline:
            self.app.processEvents()
            if not self.window.media.jobs:
                break
            time.sleep(0.01)
        self.assertEqual(self.window.media.jobs, {})

    def test_disc_page_defaults_to_wav_and_rips_7zlaf_with_global_backend_metadata_and_queue_autoload(self):
        page = self.window.disc_page
        # Default format is WAV; compression profile is disabled until .7ZLAF is chosen
        self.assertEqual(page.selected_output_format(), CD_RIP_FORMAT_WAV)
        self.assertFalse(page.profile.isEnabled())
        self.assertEqual(page.rip_button.text(), "Rip selected tracks to WAV")

        # Switch global conversion backend to classic first to choose Aggressive profile, then switch to V6 Potato (ENCODER_BACKEND_LOW_END)
        classic_idx = self.window.encoder_backend_combo.findData(ENCODER_BACKEND_CLASSIC)
        self.assertGreaterEqual(classic_idx, 0)
        self.window.encoder_backend_combo.setCurrentIndex(classic_idx)

        # Select .7ZLAF format and Aggressive profile on DiscPage (enabled for classic)
        z7_idx = page.output_format.findData(CD_RIP_FORMAT_7ZLAF)
        self.assertGreaterEqual(z7_idx, 0)
        page.output_format.setCurrentIndex(z7_idx)
        self.assertTrue(page.profile.isEnabled())
        page.profile.setCurrentText("Aggressive")
        self.assertEqual(self.settings.value("cd/output_format", type=str), CD_RIP_FORMAT_7ZLAF)
        self.assertEqual(self.settings.value("cd/compression_profile", type=str), "Aggressive")

        # Switch global conversion backend in Settings > Conversion to V6 Potato (ENCODER_BACKEND_LOW_END):
        # profile combo disables while preserving stored Aggressive selection
        low_end_idx = self.window.encoder_backend_combo.findData(ENCODER_BACKEND_LOW_END)
        self.assertGreaterEqual(low_end_idx, 0)
        self.window.encoder_backend_combo.setCurrentIndex(low_end_idx)
        self.assertEqual(page.selected_encoder_backend(), ENCODER_BACKEND_LOW_END)
        self.assertFalse(page.profile.isEnabled())
        self.assertEqual(page.profile.currentText(), "Aggressive")
        self.assertEqual(self.settings.value("cd/compression_profile", type=str), "Aggressive")
        self.assertEqual(page.rip_button.text(), "Rip selected tracks to .7ZLAF")
        self.assertIn("V6 Potato", page.format_notice.text())

        pcms = _make_fake_cd_track_pcms((3, 2))
        tracks = [
            {"track": 1, "start_lba": 0, "sectors": 3, "duration": 3 / 75},
            {"track": 2, "start_lba": 3, "sectors": 2, "duration": 2 / 75},
        ]
        toc = {"device": "ui-cd0", "leadout_lba": 5, "tracks": tracks}
        page.disc_loaded(toc)
        provider_meta = {
            "artist": "Qt Studio",
            "album": "Lossless Horizon",
            "year": "2026",
            "source": "MusicBrainz",
            "art_bytes": self.art_png,
            "tracks": [{"title": "Glass Overture"}, {"title": "Prism Finale"}],
        }
        page.display_metadata(toc, provider_meta)
        self.assertIn("embedded in ripped .7ZLAF files", self.window.activity.text())

        out_dir = self.root / "ui-7zlaf-rips"
        page.output.setText(str(out_dir))
        self.window.placeholder_toggles["cd_ctdb_var"].setChecked(False)
        self.window.placeholder_toggles["cd_use_c2_var"].setChecked(False)
        self.window.placeholder_toggles["cd_autoload_var"].setChecked(True)
        self.window.placeholder_toggles["cd_savelog_var"].setChecked(True)

        def fake_rip(_dev, info, wav_out, *_a, **_kw):
            _write_stereo_cd_wav(Path(wav_out), pcms[int(info["track"]) - 1])
            return {"crc32": "cafe1234", "engine": "ui-mock", "retries": 0}

        with patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip):
            page.rip()
            self._wait_jobs()

        self.assertEqual(self.errors, [])
        t1_path = out_dir / "01 - Glass Overture.7ZLAF"
        t2_path = out_dir / "02 - Prism Finale.7ZLAF"
        self.assertTrue(t1_path.is_file())
        self.assertTrue(t2_path.is_file())
        self.assertIn(t1_path, self.window.audio_queue.paths)
        self.assertIn(t2_path, self.window.audio_queue.paths)

        meta1, dec1 = decode_track(t1_path, Cancellation(), lambda _m: None)
        meta2, dec2 = decode_track(t2_path, Cancellation(), lambda _m: None)
        self.assertEqual(dec1, pcms[0])
        self.assertEqual(dec2, pcms[1])
        self.assertEqual(meta1["tags"]["title"], "Glass Overture")
        self.assertEqual(meta1["tags"]["artist"], "Qt Studio")
        self.assertEqual(meta1["tags"]["album"], "Lossless Horizon")
        self.assertEqual(meta1["tags"]["tracknumber"], "01/02")
        self.assertEqual(meta2["tags"]["title"], "Prism Finale")
        self.assertTrue(meta1["art_bytes"])

        # Also verify real low_end_parallel / v6_standard CD rip
        if ENCODER_BACKEND_LOW_END_PARALLEL in ENCODER_BACKENDS_BY_ID:
            par_dir = self.root / "ui-parallel-rips"
            with patch("media_services.disc_presence", return_value="ready"), \
                 patch.object(self.core, "read_cd_toc", return_value=toc), \
                 patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip):
                par_summary = rip_tracks(
                    toc,
                    [tracks[0]],
                    par_dir,
                    Cancellation(),
                    lambda _m: None,
                    artwork=self.art_png,
                    output_format=CD_RIP_FORMAT_7ZLAF,
                    profile="Fast",
                    encoder_backend=ENCODER_BACKEND_LOW_END_PARALLEL,
                    metadata=provider_meta,
                )
            self.assertIn("Ripped 1 tracks to .7ZLAF", par_summary)
            par_meta, par_pcm = self.core.decode_7zlaf(str(par_dir / "01 - Glass Overture.7ZLAF"))
            self.assertEqual(par_pcm, pcms[0])
            self.assertEqual(par_meta["tags"]["title"], "Glass Overture")

    def test_conversion_pages_real_encode_propagate_lookup_and_custom_artwork_and_metadata(self):
        pcms = _make_fake_cd_track_pcms((2, 2))
        lookup_art = _make_cover_png(color=(30, 160, 90))
        custom_art = _make_cover_png(color=(210, 95, 35))
        custom_art_file = self.root / "custom_cover.png"
        custom_art_file.write_bytes(custom_art)
        corrupt_art_file = self.root / "corrupt_cover.png"
        corrupt_art_file.write_bytes(b"not-a-valid-image")

        # 1) Single-track ConversionPage: online lookup -> real encode -> verify PCM, tags, and lookup cover
        single_dir = self.root / "SingleIn"
        single_dir.mkdir()
        single_src = single_dir / "single_src.wav"
        _write_stereo_cd_wav(single_src, pcms[0])
        single_page = self.window.single_conversion
        single_page.source.setText(str(single_src))
        single_page.title_entry.setText("Aurora")
        single_page.artist_entry.setText("Carbon Ensemble")
        itunes_hits = [{
            "title": "Aurora",
            "artist": "Carbon Ensemble",
            "album": "Northern Light",
            "year": "2026",
            "art_urls": ["https://example.invalid/aurora.png"],
        }]
        with patch.object(self.core, "search_itunes_online", return_value=itunes_hits), \
             patch.object(self.core, "fetch_first_available_art", return_value=lookup_art):
            single_page.lookup.click()
            self._wait_jobs()
        self.assertEqual(self.errors, [])
        self.assertEqual(single_page.album_entry.text(), "Northern Light")
        self.assertEqual(single_page.year_entry.text(), "2026")
        self.assertEqual(single_page.lookup_artwork, lookup_art)

        single_out = self.root / "single_lookup_out.7ZLAF"
        single_page.output.setText(str(single_out))
        single_page.convert()
        self._wait_jobs()
        self.assertEqual(self.errors, [])
        s_meta, s_pcm = self.core.decode_7zlaf(str(single_out))
        self.assertEqual(s_pcm, pcms[0])
        self.assertEqual(s_meta["tags"]["title"], "Aurora")
        self.assertEqual(s_meta["tags"]["artist"], "Carbon Ensemble")
        self.assertEqual(s_meta["tags"]["album"], "Northern Light")
        self.assertEqual(s_meta["tags"]["year"], "2026")
        s_tags, s_art = read_v5_metadata(single_out, Cancellation(), lambda _m: None)
        self.assertEqual(s_tags["album"], "Northern Light")
        with PIL.Image.open(io.BytesIO(lookup_art)) as exp_im, PIL.Image.open(io.BytesIO(s_art)) as got_im:
            self.assertEqual(exp_im.convert("RGBA").tobytes(), got_im.convert("RGBA").tobytes())

        # Custom local artwork path overrides lookup_artwork; corrupt local artwork fails closed without output
        single_bad_out = self.root / "single_bad_art.7ZLAF"
        single_page.output.setText(str(single_bad_out))
        single_page.artwork.setText(str(corrupt_art_file))
        self.assertIsNone(single_page.lookup_artwork)
        single_page.convert()
        self._wait_jobs()
        self.assertTrue(self.errors)
        self.assertFalse(single_bad_out.exists())
        self.errors.clear()

        single_custom_out = self.root / "single_custom_art.7ZLAF"
        single_page.output.setText(str(single_custom_out))
        single_page.artwork.setText(str(custom_art_file))
        single_page.convert()
        self._wait_jobs()
        self.assertEqual(self.errors, [])
        _ctags, c_art = read_v5_metadata(single_custom_out, Cancellation(), lambda _m: None)
        with PIL.Image.open(io.BytesIO(custom_art)) as exp_im, PIL.Image.open(io.BytesIO(c_art)) as got_im:
            self.assertEqual(exp_im.convert("RGBA").tobytes(), got_im.convert("RGBA").tobytes())

        # 2) Batch ConversionPage: online lookup -> real folder encode -> common album/year + cover on every track
        album_src = self.root / "AlbumIn"
        album_out = self.root / "AlbumOut"
        album_src.mkdir()
        t1_in = album_src / "01 First.flac"
        t2_in = album_src / "02 Second.flac"
        arr1 = np.frombuffer(pcms[0], dtype="<i2").reshape(-1, 2)
        arr2 = np.frombuffer(pcms[1], dtype="<i2").reshape(-1, 2)
        self.core.sf.write(str(t1_in), arr1, 44100, subtype="PCM_16")
        self.core.sf.write(str(t2_in), arr2, 44100, subtype="PCM_16")
        self.core.write_tags_art_to_file(str(t1_in), {"title": "First Movement", "artist": "Carbon Ensemble"}, b"")
        self.core.write_tags_art_to_file(str(t2_in), {"title": "Second Movement", "artist": "Carbon Ensemble"}, b"")

        batch_page = self.window.batch_conversion
        batch_page.source.setText(str(album_src))
        batch_hits = [{
            "title": "First Movement",
            "artist": "Carbon Ensemble",
            "album": "Symphony in V5",
            "year": "2025",
            "art_urls": ["https://example.invalid/symphony.png"],
        }]
        with patch.object(self.core, "search_itunes_online", return_value=batch_hits), \
             patch.object(self.core, "fetch_first_available_art", return_value=lookup_art):
            batch_page.lookup.click()
            self._wait_jobs()
        self.assertEqual(self.errors, [])
        self.assertTrue(self.window.placeholder_toggles["batch_override_tags_var"].isChecked())
        self.assertEqual(batch_page.album_entry.text(), "Symphony in V5")
        self.assertEqual(batch_page.year_entry.text(), "2025")

        batch_page.output.setText(str(album_out))
        batch_page.convert()
        self._wait_jobs()
        self.assertEqual(self.errors, [])

        for out_name, exp_pcm, exp_title in (
            ("01 First.7ZLAF", pcms[0], "First Movement"),
            ("02 Second.7ZLAF", pcms[1], "Second Movement"),
        ):
            out_file = album_out / out_name
            self.assertTrue(out_file.is_file())
            b_meta, b_pcm = self.core.decode_7zlaf(str(out_file))
            self.assertEqual(b_pcm, exp_pcm)
            self.assertEqual(b_meta["tags"]["title"], exp_title)
            self.assertEqual(b_meta["tags"]["artist"], "Carbon Ensemble")
            self.assertEqual(b_meta["tags"]["album"], "Symphony in V5")
            self.assertEqual(b_meta["tags"]["year"], "2025")
            _b_hdr_tags, b_hdr_art = read_v5_metadata(out_file, Cancellation(), lambda _m: None)
            with PIL.Image.open(io.BytesIO(lookup_art)) as exp_im, PIL.Image.open(io.BytesIO(b_hdr_art)) as got_im:
                self.assertEqual(exp_im.convert("RGBA").tobytes(), got_im.convert("RGBA").tobytes())

    def test_disc_page_read_mode_selector_defaults_secure_shows_unverified_fast_notice_and_preserves_c2_ctdb(self):
        disc_page = self.window.disc_page
        c2_toggle = self.window.placeholder_toggles["cd_use_c2_var"]
        ctdb_toggle = self.window.placeholder_toggles["cd_ctdb_var"]

        self.assertEqual(disc_page.selected_read_mode(), CD_READ_MODE_SECURE)
        self.assertNotIn("CD read is not verified", disc_page.format_notice.text())

        c2_toggle.setChecked(True)
        ctdb_toggle.setChecked(True)

        fast_idx = disc_page.read_mode.findData(CD_READ_MODE_FAST)
        self.assertGreaterEqual(fast_idx, 0)
        disc_page.read_mode.setCurrentIndex(fast_idx)

        self.assertEqual(disc_page.selected_read_mode(), CD_READ_MODE_FAST)
        self.assertEqual(self.settings.value("cd/read_mode", type=str), CD_READ_MODE_FAST)
        self.assertIn("CD read is not verified", disc_page.format_notice.text())
        self.assertTrue(c2_toggle.isChecked())
        self.assertTrue(ctdb_toggle.isChecked())

        fmt_7z_idx = disc_page.output_format.findData(CD_RIP_FORMAT_7ZLAF)
        disc_page.output_format.setCurrentIndex(fmt_7z_idx)
        self.assertIn("Exact PCM SHA-256", disc_page.format_notice.text())
        self.assertIn("CD read is not verified", disc_page.format_notice.text())

        # Dispatch from DiscPage passes read_mode, use_c2, and use_ctdb independently
        pcms = _make_fake_cd_track_pcms((2,))
        tracks = [{"track": 1, "start_lba": 0, "sectors": 2, "duration": 1}]
        toc = {"device": "ui-fast-cd", "leadout_lba": 2, "ctdb_toc": "0:2", "tracks": tracks}
        disc_page.drives.addItem("ui-fast-cd")
        disc_page.disc_loaded(toc)
        out_dir = self.root / "ui-fast-dispatch"
        disc_page.output.setText(str(out_dir))

        seen_ec_modes = []
        seen_c2 = []

        def fake_rip(_dev, _info, wav_out, _eng, ec_mode, _ce, *, c2_cfg=None, **_kw):
            seen_ec_modes.append(ec_mode)
            seen_c2.append(bool(c2_cfg and c2_cfg.get("supported")))
            _write_stereo_cd_wav(Path(wav_out), pcms[0])
            return {"crc32": "cafebabe", "engine": "ui-cd", "retries": 0}

        ctdb_toggle.setChecked(False)
        with patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "probe_drive_c2_support", return_value={"supported": True, "detail": "ok"}), \
             patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_rip):
            disc_page.rip()
            self._wait_jobs()
        self.assertEqual(self.errors, [])
        self.assertEqual(seen_ec_modes, ["Burst"])
        self.assertEqual(seen_c2, [True])
        self.assertTrue((out_dir / "Track 01.7ZLAF").is_file())

    def test_manual_online_search_ambiguous_chooser_replaces_metadata_and_art_across_single_batch_and_cd(self):
        pcms = _make_fake_cd_track_pcms((2, 2))
        wrong_art = _make_cover_png(color=(190, 25, 25))
        chosen_single_art = _make_cover_png(color=(25, 130, 210))
        chosen_batch_art = _make_cover_png(color=(40, 175, 95))
        chosen_cd_art = _make_cover_png(color=(155, 70, 200))

        seen_queries = []

        def assert_rgba_matches(expected_png: bytes, got_img_bytes: bytes):
            with PIL.Image.open(io.BytesIO(expected_png)) as exp_im, PIL.Image.open(io.BytesIO(got_img_bytes)) as got_im:
                self.assertEqual(exp_im.convert("RGBA").tobytes(), got_im.convert("RGBA").tobytes())

        # =========================================================================
        # 1) SINGLE-TRACK CONVERSION: ambiguous results -> never auto-apply first hit -> preview -> explicit override
        # =========================================================================
        single_dir = self.root / "ManualSingleIn"
        single_dir.mkdir()
        single_src = single_dir / "track01.wav"
        _write_stereo_cd_wav(single_src, pcms[0])
        stale_local_art = self.root / "stale_wrong_cover.png"
        stale_local_art.write_bytes(wrong_art)

        single_page = self.window.single_conversion
        single_page.source.setText(str(single_src))
        single_page.title_entry.setText("Wrong Auto Title")
        single_page.artist_entry.setText("Wrong Auto Artist")
        single_page.album_entry.setText("Wrong Auto Album")
        single_page.year_entry.setText("1999")
        single_page.artwork.setText(str(stale_local_art))

        ambiguous_single_hits = [
            {
                "title": "Solstice (Karaoke Tribute)",
                "artist": "Tribute Cover Band",
                "album": "Karaoke Hits Vol. 9",
                "year": "2018",
                "art_urls": ["https://example.invalid/wrong_karaoke.png"],
            },
            {
                "title": "Solstice (Original Studio Master)",
                "artist": "Helios Trio",
                "album": "Equinox Sessions",
                "year": "2024",
                "art_urls": ["https://example.invalid/equinox_cover.png"],
            },
        ]

        def fake_single_itunes(query, limit=12, entity="song", **_kw):
            self.assertIsInstance(query, str)
            self.assertLess(len(query), 200)
            self.assertEqual(entity, "song")
            seen_queries.append(("single", query, limit))
            return ambiguous_single_hits

        def fake_art_fetch(urls):
            url = urls[0] if urls else ""
            if "equinox_cover" in url:
                return chosen_single_art
            if "batch_correct" in url:
                return chosen_batch_art
            if "cd_correct" in url:
                return chosen_cd_art
            return wrong_art

        single_page.manual_search_toggle.setChecked(True)
        self.assertFalse(single_page.manual_search.isHidden())
        single_page.manual_search.query_edit.setText("Helios Trio Solstice")

        with patch.object(self.core, "search_itunes_online", side_effect=fake_single_itunes), \
             patch.object(self.core, "fetch_first_available_art", side_effect=fake_art_fetch):
            single_page.manual_search.search_button.click()
            self._wait_jobs()

            # Crucial: first hit was NOT applied silently; existing fields & local artwork remain untouched
            self.assertEqual(single_page.manual_search.results_list.count(), 2)
            self.assertEqual(single_page.manual_search.results_list.currentRow(), -1)
            self.assertFalse(single_page.manual_search.apply_button.isEnabled())
            self.assertEqual(single_page.title_entry.text(), "Wrong Auto Title")
            self.assertEqual(single_page.artist_entry.text(), "Wrong Auto Artist")
            self.assertEqual(single_page.album_entry.text(), "Wrong Auto Album")
            self.assertEqual(single_page.artwork.text(), str(stale_local_art))

            # Select result index 1 -> previews Artist/Title/Album/Year + cover pixmap, still without mutating form fields
            single_page.manual_search.results_list.setCurrentRow(1)
            self._wait_jobs()
            preview_txt = single_page.manual_search.preview_text.text()
            self.assertIn("Helios Trio", preview_txt)
            self.assertIn("Solstice (Original Studio Master)", preview_txt)
            self.assertIn("Equinox Sessions", preview_txt)
            self.assertIn("2024", preview_txt)
            self.assertIsNotNone(single_page.manual_search.preview_art.pixmap())
            self.assertFalse(single_page.manual_search.preview_art.pixmap().isNull())
            self.assertEqual(single_page.title_entry.text(), "Wrong Auto Title")

            # Explicit Apply overrides previously detected tags & clears stale local artwork path in favor of chosen cover
            single_page.manual_search.apply_button.click()
            self._wait_jobs()

        self.assertEqual(self.errors, [])
        self.assertEqual(single_page.title_entry.text(), "Solstice (Original Studio Master)")
        self.assertEqual(single_page.artist_entry.text(), "Helios Trio")
        self.assertEqual(single_page.album_entry.text(), "Equinox Sessions")
        self.assertEqual(single_page.year_entry.text(), "2024")
        self.assertEqual(single_page.artwork.text(), "")
        self.assertEqual(single_page.lookup_artwork, chosen_single_art)

        single_out = self.root / "manual_single_out.7ZLAF"
        single_page.output.setText(str(single_out))
        single_page.convert()
        self._wait_jobs()
        self.assertEqual(self.errors, [])
        sm_meta, sm_pcm = self.core.decode_7zlaf(str(single_out))
        self.assertEqual(sm_pcm, pcms[0])
        self.assertEqual(sm_meta["tags"]["title"], "Solstice (Original Studio Master)")
        self.assertEqual(sm_meta["tags"]["artist"], "Helios Trio")
        self.assertEqual(sm_meta["tags"]["album"], "Equinox Sessions")
        self.assertEqual(sm_meta["tags"]["year"], "2024")
        _, sm_art = read_v5_metadata(single_out, Cancellation(), lambda _m: None)
        assert_rgba_matches(chosen_single_art, sm_art)

        # =========================================================================
        # 2) BATCH ALBUM CONVERSION: ambiguous results -> explicit override replaces album/artist/year/art & preserves per-track titles
        # =========================================================================
        batch_in = self.root / "ManualBatchIn"
        batch_out = self.root / "ManualBatchOut"
        batch_in.mkdir()
        b_t1 = batch_in / "01 Prelude.flac"
        b_t2 = batch_in / "02 Fugue.flac"
        self.core.sf.write(str(b_t1), np.frombuffer(pcms[0], dtype="<i2").reshape(-1, 2), 44100, subtype="PCM_16")
        self.core.sf.write(str(b_t2), np.frombuffer(pcms[1], dtype="<i2").reshape(-1, 2), 44100, subtype="PCM_16")
        self.core.write_tags_art_to_file(str(b_t1), {"title": "Prelude in C", "artist": "Wrong Tag Artist", "album": "Wrong Tag Album"}, wrong_art)
        self.core.write_tags_art_to_file(str(b_t2), {"title": "Fugue in C", "artist": "Wrong Tag Artist", "album": "Wrong Tag Album"}, wrong_art)

        batch_page = self.window.batch_conversion
        batch_page.source.setText(str(batch_in))
        self.window.placeholder_toggles["batch_override_tags_var"].setChecked(False)
        batch_page.artist_entry.setText("Wrong Batch Artist")
        batch_page.album_entry.setText("Wrong Batch Album")
        batch_page.year_entry.setText("1980")
        batch_page.lookup_artwork = wrong_art

        ambiguous_batch_albums = {
            "resultCount": 2,
            "results": [
                {
                    "artistName": "Wrong Compilation Orchestra",
                    "collectionName": "Classical Sampler",
                    "releaseDate": "2005-01-01T00:00:00Z",
                    "artworkUrl100": "https://example.invalid/wrong_batch_100x100bb.jpg",
                },
                {
                    "artistName": "Clara Quartet",
                    "collectionName": "Counterpoint Complete",
                    "releaseDate": "2025-09-15T00:00:00Z",
                    "artworkUrl100": "https://example.invalid/batch_correct_100x100bb.jpg",
                },
            ],
        }

        batch_page.manual_search_toggle.setChecked(True)
        batch_page.manual_search.query_edit.setText("Clara Quartet Counterpoint")
        with patch.object(self.core, "http_get_json", return_value=ambiguous_batch_albums), \
             patch.object(self.core, "fetch_first_available_art", side_effect=fake_art_fetch):
            batch_page.manual_search.search_button.click()
            self._wait_jobs()

            # First hit NOT applied silently
            self.assertEqual(batch_page.manual_search.results_list.count(), 2)
            self.assertEqual(batch_page.artist_entry.text(), "Wrong Batch Artist")
            self.assertEqual(batch_page.lookup_artwork, wrong_art)

            batch_page.manual_search.results_list.setCurrentRow(1)
            self._wait_jobs()
            self.assertIn("Clara Quartet", batch_page.manual_search.preview_text.text())
            self.assertIn("Counterpoint Complete", batch_page.manual_search.preview_text.text())
            self.assertIn("preserves per-track titles", batch_page.manual_search.preview_text.text())

            batch_page.manual_search.apply_button.click()
            self._wait_jobs()

        self.assertEqual(self.errors, [])
        self.assertTrue(self.window.placeholder_toggles["batch_override_tags_var"].isChecked())
        self.assertEqual(batch_page.artist_entry.text(), "Clara Quartet")
        self.assertEqual(batch_page.album_entry.text(), "Counterpoint Complete")
        self.assertEqual(batch_page.year_entry.text(), "2025")
        self.assertEqual(batch_page.lookup_artwork, chosen_batch_art)

        batch_page.output.setText(str(batch_out))
        batch_page.convert()
        self._wait_jobs()
        self.assertEqual(self.errors, [])
        for fname, exp_pcm, exp_track_title in (
            ("01 Prelude.7ZLAF", pcms[0], "Prelude in C"),
            ("02 Fugue.7ZLAF", pcms[1], "Fugue in C"),
        ):
            bf_meta, bf_pcm = self.core.decode_7zlaf(str(batch_out / fname))
            self.assertEqual(bf_pcm, exp_pcm)
            self.assertEqual(bf_meta["tags"]["title"], exp_track_title)
            self.assertEqual(bf_meta["tags"]["artist"], "Clara Quartet")
            self.assertEqual(bf_meta["tags"]["album"], "Counterpoint Complete")
            self.assertEqual(bf_meta["tags"]["year"], "2025")
            _, bf_art = read_v5_metadata(batch_out / fname, Cancellation(), lambda _m: None)
            assert_rgba_matches(chosen_batch_art, bf_art)

        # =========================================================================
        # 3) CD RIPPER: wrong auto-detected TOC metadata -> manual search -> explicit override -> verified .7ZLAF rip
        # =========================================================================
        disc_page = self.window.disc_page
        cd_tracks = [
            {"track": 1, "start_lba": 0, "sectors": 2, "duration": 1},
            {"track": 2, "start_lba": 2, "sectors": 2, "duration": 1},
        ]
        cd_toc = {"device": "manual-cd0", "leadout_lba": 4, "ctdb_toc": "0:2:4", "tracks": cd_tracks}
        disc_page.drives.clear()
        disc_page.drives.addItem("manual-cd0")
        disc_page.disc_loaded(cd_toc)

        # Simulate wrong auto-detected disc metadata & artwork
        disc_page.display_metadata(
            cd_toc,
            {
                "artist": "Wrong Auto Band",
                "album": "Wrong Auto Disc",
                "year": "1994",
                "source": "GnuDB",
                "tracks": [{"track": 1, "title": "Wrong Track One"}, {"track": 2, "title": "Wrong Track Two"}],
                "art_bytes": wrong_art,
            },
        )
        self.assertEqual(disc_page.table.item(0, 3).text(), "Wrong Track One")
        self.assertEqual(disc_page.disc_artwork, wrong_art)

        cd_itunes_hits = [
            {
                "source": "iTunes",
                "artist": "Wrong Remaster Band",
                "album": "Wrong Deluxe Bonus Disc",
                "year": "2011",
                "art_urls": ["https://example.invalid/wrong_cd_100x100bb.jpg"],
            }
        ]
        cd_mb_toc_result = {
            "artist": "Vespera",
            "album": "Nocturne Op. 7",
            "year": "2026",
            "source": "MusicBrainz",
            "tracks": [{"track": 1, "title": "Moonlit Overture"}, {"track": 2, "title": "Starlight Coda"}],
            "art_bytes": chosen_cd_art,
        }

        disc_page.manual_search_toggle.setChecked(True)
        disc_page.manual_search.query_edit.setText("Vespera Nocturne")
        with patch.object(self.core, "search_itunes_online", return_value=cd_itunes_hits), \
             patch.object(self.core, "_musicbrainz_cd_lookup_direct", return_value=cd_mb_toc_result), \
             patch.object(self.core, "_ctdb_xml_metadata_fallback", return_value=None, create=True), \
             patch.object(self.core, "_gnudb_cddb_metadata_fallback", return_value=None, create=True), \
             patch.object(self.core, "fetch_first_available_art", side_effect=fake_art_fetch):
            disc_page.manual_search.search_button.click()
            self._wait_jobs()

            # Both candidates listed; neither auto-applied; wrong auto-detected metadata still untouched
            self.assertEqual(disc_page.manual_search.results_list.count(), 2)
            self.assertEqual(disc_page.table.item(0, 3).text(), "Wrong Track One")
            self.assertEqual(disc_page.disc_artwork, wrong_art)

            # Choose candidate 0 (MusicBrainz TOC: Vespera - Nocturne Op. 7 with 2 track titles) and apply explicitly
            disc_page.manual_search.results_list.setCurrentRow(0)
            self._wait_jobs()
            self.assertIn("Vespera", disc_page.manual_search.preview_text.text())
            self.assertIn("2 track titles", disc_page.manual_search.preview_text.text())

            disc_page.manual_search.apply_button.click()
            self._wait_jobs()

        self.assertEqual(self.errors, [])
        self.assertIn("Vespera - Nocturne Op. 7 - 2026", disc_page.disc_metadata.text())
        self.assertEqual(disc_page.table.item(0, 3).text(), "Moonlit Overture")
        self.assertEqual(disc_page.table.item(1, 3).text(), "Starlight Coda")
        self.assertEqual(disc_page.disc_artwork, chosen_cd_art)

        # Rip to .7ZLAF and verify overridden tags + artwork embed cleanly
        cd_out_dir = self.root / "ManualCdRip7z"
        disc_page.output_format.setCurrentIndex(disc_page.output_format.findData(CD_RIP_FORMAT_7ZLAF))
        disc_page.output.setText(str(cd_out_dir))

        def fake_cd_rip(_dev, info, wav_out, *_a, **_kw):
            _write_stereo_cd_wav(Path(wav_out), pcms[int(info["track"]) - 1])
            return {"crc32": "feedface", "engine": "manual-cd", "retries": 0}

        with patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=cd_toc), \
             patch.object(self.core, "rip_cd_track_to_wav", side_effect=fake_cd_rip):
            disc_page.rip()
            self._wait_jobs()
        self.assertEqual(self.errors, [])
        cd1_meta, cd1_pcm = self.core.decode_7zlaf(str(cd_out_dir / "01 - Moonlit Overture.7ZLAF"))
        self.assertEqual(cd1_pcm, pcms[0])
        self.assertEqual(cd1_meta["tags"]["title"], "Moonlit Overture")
        self.assertEqual(cd1_meta["tags"]["artist"], "Vespera")
        self.assertEqual(cd1_meta["tags"]["album"], "Nocturne Op. 7")
        self.assertEqual(cd1_meta["tags"]["year"], "2026")
        _, cd1_art = read_v5_metadata(cd_out_dir / "01 - Moonlit Overture.7ZLAF", Cancellation(), lambda _m: None)
        assert_rgba_matches(chosen_cd_art, cd1_art)

        # Applying an album-only candidate (0 track titles) clears stale wrong track titles while still applying artist/album/year
        with patch.object(self.core, "fetch_first_available_art", return_value=chosen_single_art):
            disc_page.manual_search.results_list.setCurrentRow(1)
            self._wait_jobs()
            disc_page.manual_search.apply_button.click()
            self._wait_jobs()
        self.assertEqual(disc_page.table.item(0, 3).text(), "")
        self.assertEqual(disc_page.table.item(1, 3).text(), "")
        self.assertEqual(disc_page.disc_meta_result["artist"], "Wrong Remaster Band")
        self.assertTrue(disc_page.disc_meta_result["manual_override"])
        self.assertTrue(seen_queries)

    def test_cd_auto_load_queues_without_autoplay_updates_online_metadata_artwork_and_guards_manual_override(self):
        import threading
        from PySide6.QtGui import QColor
        from PySide6.QtWidgets import QLabel
        from qt_preview import AlbumArt

        pcms = _make_fake_cd_track_pcms((4, 4))
        existing_wav = self.root / "existing_user_track.wav"
        _write_stereo_cd_wav(existing_wav, pcms[0])
        self.window.open_paths([str(existing_wav)], autoplay=False)
        self.assertEqual(len(self.window.audio_queue.paths), 1)
        self.assertEqual(self.window.audio_queue.paths[0], existing_wav)

        online_art = _make_cover_png(color=(12, 180, 95))
        manual_art = _make_cover_png(color=(210, 40, 175))
        late_wrong_art = _make_cover_png(color=(220, 20, 20))

        cd_tracks = [
            {"track": 1, "start_lba": 0, "sectors": 4, "duration": 2},
            {"track": 2, "start_lba": 4, "sectors": 4, "duration": 3},
        ]
        toc = {"device": "auto-cd0", "leadout_lba": 8, "ctdb_toc": "0:4:8", "tracks": cd_tracks}
        online_meta = {
            "artist": "Aurora Quartet",
            "album": "Northern Glass",
            "year": "2026",
            "source": "MusicBrainz",
            "tracks": [
                {"track": 1, "title": "First Frost"},
                {"track": 2, "title": "Polar Dawn"},
            ],
            "art_bytes": online_art,
        }

        disc_page = self.window.disc_page
        disc_page.drives.clear()

        # 1) Startup inserted disc: drive discovery triggers immediate follow-up poll -> queues CD + online metadata/art, NEVER auto-plays
        lookup_calls = 0

        def fake_lookup(_tracks, _leadout):
            nonlocal lookup_calls
            lookup_calls += 1
            return online_meta

        with patch.object(self.window.media, "play_index", wraps=self.window.media.play_index) as play_spy, \
             patch.object(self.core, "detect_optical_drives", return_value=["auto-cd0"]), \
             patch("media_pages.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "fetch_cd_metadata_and_art_full", side_effect=fake_lookup):
            disc_page.poll_disc()
            self._wait_jobs()
            QTest.qWait(30)
            self._wait_jobs()

            # Repeat poll on same inserted disc must NOT duplicate queue items or re-fetch online metadata
            disc_page.poll_disc()
            self._wait_jobs()

            play_spy.assert_not_called()

        self.assertEqual(self.errors, [])
        self.assertEqual(lookup_calls, 1)
        self.assertEqual(self.window.media.playback_state, "stopped")
        self.assertIsNone(self.window.media.path)
        self.assertIsNone(self.window.media.engine)

        # User's pre-existing local file preserved at index 0; 2 CDTrackItems added once with online tags + cover art
        self.assertEqual(len(self.window.audio_queue.paths), 3)
        self.assertEqual(self.window.audio_queue.paths[0], existing_wav)
        cd_item_1 = self.window.audio_queue.paths[1]
        cd_item_2 = self.window.audio_queue.paths[2]
        self.assertTrue(cd_item_1.is_cd_track and cd_item_2.is_cd_track)
        self.assertEqual(cd_item_1.title, "First Frost")
        self.assertEqual(cd_item_2.title, "Polar Dawn")
        self.assertEqual(cd_item_1.artist, "Aurora Quartet")
        self.assertEqual(cd_item_1.album, "Northern Glass")
        self.assertEqual(cd_item_1.year, "2026")
        self.assertEqual(cd_item_1.art_bytes, online_art)

        # Main, mini, and fullscreen AlbumArt + track/artist labels reflect queued CD while still stopped!
        art_widgets = self.window.findChildren(AlbumArt)
        self.assertGreaterEqual(len(art_widgets), 2)
        for art_w in art_widgets:
            self.assertEqual(art_w.accessibleName(), "Album artwork")
            self.assertEqual(art_w.artwork.toImage().pixelColor(0, 1), QColor(12, 180, 95))
        for lbl in self.window.findChildren(QLabel, "currentTrack"):
            self.assertEqual(lbl.text(), "First Frost")
        for lbl in self.window.findChildren(QLabel, "currentArtist"):
            self.assertIn("Aurora Quartet", lbl.text())
            self.assertIn("Northern Glass", lbl.text())

        # Selecting queued CD Track 2 previews its title without starting playback
        self.window.queue_list.setCurrentRow(2)
        for lbl in self.window.findChildren(QLabel, "currentTrack"):
            self.assertEqual(lbl.text(), "Polar Dawn")
        self.assertEqual(self.window.media.playback_state, "stopped")
        self.assertIsNone(self.window.media.path)

        # Explicit Play button click plays the selected CD track
        good_cd_pcm = lambda _lba, count: np.zeros((count * 588, 2), dtype="<i2").tobytes()
        with patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch(
                 "media_controller.open_direct_cd_track",
                 side_effect=lambda *args, **kw: open_direct_cd_track(*args, reader=good_cd_pcm, **kw),
             ):
            self.window.transports[0]["play"].click()
            self._wait_jobs()
            self.assertEqual(self.window.media.playback_state, "playing")
            self.assertEqual(self.window.media.path, cd_item_2)
            self.window.media.stop()
            self.window.display_track(None, {})

        # 2) Disc removal invalidates/removes stale CD items for that drive while keeping user's local WAV file
        with patch("media_pages.disc_presence", return_value="empty"):
            disc_page.poll_disc()
            self._wait_jobs()
        self.assertEqual(list(self.window.audio_queue.paths), [existing_wav])

        # 3) Online lookup failure visibly reports error, keeps playable local CD labels ("Track 01") and does NOT auto-play
        self.errors.clear()
        with patch("media_pages.disc_presence", return_value="ready"), \
             patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "fetch_cd_metadata_and_art_full", side_effect=OSError("Simulated provider TLS failure")):
            disc_page.scan()
            self._wait_jobs()
            QTest.qWait(20)
            self._wait_jobs()
        self.assertTrue(any("Online CD metadata lookup failed" in err for err in self.errors))
        self.assertEqual(self.window.media.playback_state, "stopped")
        self.assertEqual(len(self.window.audio_queue.paths), 3)
        self.assertEqual(self.window.audio_queue.paths[1].title, "Track 01")
        self.assertEqual(self.window.audio_queue.paths[2].title, "Track 02")
        self.errors.clear()

        # 4) Manual release override is protected by generation/source token against late in-flight auto lookup
        lookup_started = threading.Event()
        release_lookup = threading.Event()

        def slow_late_lookup(_tracks, _leadout):
            lookup_started.set()
            release_lookup.wait(timeout=5.0)
            return {
                "artist": "Late Wrong Auto Artist",
                "album": "Late Wrong Auto Album",
                "year": "1991",
                "source": "GnuDB",
                "tracks": [
                    {"track": 1, "title": "Wrong Late 1"},
                    {"track": 2, "title": "Wrong Late 2"},
                ],
                "art_bytes": late_wrong_art,
            }

        with patch("media_pages.disc_presence", return_value="ready"), \
             patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "fetch_cd_metadata_and_art_full", side_effect=slow_late_lookup):
            disc_page.scan()
            deadline = time.monotonic() + 5.0
            while not lookup_started.is_set() and time.monotonic() < deadline:
                QTest.qWait(10)
            self.assertTrue(lookup_started.is_set())

            # User manually chooses and applies release BEFORE slow auto-lookup finishes
            disc_page.apply_manual_metadata(
                {
                    "artist": "Chosen Manual Ensemble",
                    "album": "Manual Masterpiece",
                    "year": "2025",
                    "source": "MusicBrainz (Manual)",
                    "tracks": [
                        {"track": 1, "title": "Manual Movement I"},
                        {"track": 2, "title": "Manual Movement II"},
                    ],
                },
                manual_art,
            )
            release_lookup.set()
            self._wait_jobs()

        self.assertEqual(self.errors, [])
        self.assertEqual(disc_page.disc_meta_result["artist"], "Chosen Manual Ensemble")
        self.assertEqual(disc_page.table.item(0, 3).text(), "Manual Movement I")
        self.assertEqual(self.window.audio_queue.paths[1].title, "Manual Movement I")
        self.assertEqual(self.window.audio_queue.paths[1].artist, "Chosen Manual Ensemble")
        self.assertEqual(self.window.audio_queue.paths[1].art_bytes, manual_art)
        self.assertEqual(self.window.findChildren(AlbumArt)[0].artwork.toImage().pixelColor(0, 1), QColor(210, 40, 175))
        self.assertEqual(self.window.media.playback_state, "stopped")

    def test_cd_settings_separated_toggles_persistence_tooltips_and_reset(self):
        from PySide6.QtWidgets import QMessageBox
        from qt_preview import PreviewWindow

        auto_load_cb = self.window.placeholder_toggles["cd_auto_load_var"]
        auto_meta_cb = self.window.cd_auto_metadata_checkbox

        # Both enabled by default with clear labels and tooltips
        self.assertTrue(auto_load_cb.isChecked())
        self.assertTrue(auto_meta_cb.isChecked())
        self.assertIn("never auto-play", auto_load_cb.text().lower())
        self.assertIn("metadata", auto_meta_cb.text().lower())
        self.assertTrue(bool(auto_load_cb.toolTip().strip()))
        self.assertTrue(bool(auto_meta_cb.toolTip().strip()))

        cd_tracks = [{"track": 1, "start_lba": 0, "sectors": 2, "duration": 1}]
        toc = {"device": "toggle-cd0", "leadout_lba": 2, "ctdb_toc": "0:2", "tracks": cd_tracks}
        disc_page = self.window.disc_page
        disc_page.drives.clear()
        disc_page.drives.addItem("toggle-cd0")

        # 1) Auto-load ON + Auto-metadata OFF -> queues local CD tracks in stopped state with ZERO network calls
        auto_meta_cb.setChecked(False)
        with patch("media_pages.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "fetch_cd_metadata_and_art_full") as net_spy:
            disc_page.poll_disc()
            self._wait_jobs()
            net_spy.assert_not_called()
        self.assertEqual(len(self.window.audio_queue.paths), 1)
        self.assertEqual(self.window.audio_queue.paths[0].title, "Track 01")
        self.assertEqual(self.window.media.playback_state, "stopped")

        # 2) Auto-load OFF + Auto-metadata OFF -> Ripper still detects inserted disc, Player queue stays empty, ZERO network calls
        self.window.clear_queue()
        disc_page.clear_disc()
        disc_page.detected_signature = None
        auto_load_cb.setChecked(False)
        with patch("media_pages.disc_presence", return_value="ready") as pres_spy, \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "fetch_cd_metadata_and_art_full") as net_spy2:
            disc_page.poll_disc()
            self._wait_jobs()
            pres_spy.assert_called_once()
            net_spy2.assert_not_called()
        self.assertIs(disc_page.toc, toc)
        self.assertEqual(list(self.window.audio_queue.paths), [])
        self.assertEqual(self.window.media.playback_state, "stopped")

        # 3) Persistence across window recreate
        reopened_settings = QSettings(str(self.root / "preview.ini"), QSettings.Format.IniFormat)
        with patch("media_pages.LinuxPlaybackSettings.refresh_devices", lambda self: None):
            window2 = PreviewWindow(reopened_settings)
        window2.disc_page.monitor_timer.stop()
        try:
            self.assertFalse(window2.placeholder_toggles["cd_auto_load_var"].isChecked())
            self.assertFalse(window2.cd_auto_metadata_checkbox.isChecked())

            # 4) Reset all settings restores both toggles to True and persists
            window2.show_message = lambda *_a, **_kw: QMessageBox.StandardButton.Yes
            window2.reset_all_settings()
            self.assertTrue(window2.placeholder_toggles["cd_auto_load_var"].isChecked())
            self.assertTrue(window2.cd_auto_metadata_checkbox.isChecked())
            self.assertTrue(reopened_settings.value("placeholders/cd_auto_load_var", False, type=bool))
            self.assertTrue(reopened_settings.value("cd/auto_online_metadata", False, type=bool))
        finally:
            window2.media.shutdown()
            window2.close()

    def test_manual_search_context_guard_failed_art_notice_and_inflight_auto_lookup_toggle_disable(self):
        statuses: list[str] = []
        self.window.media.status.connect(statuses.append)

        # 1) Existing candidate whose art preview failed explicitly notifies job_failed/status before metadata-only apply
        single_page = self.window.single_conversion
        wav_a = self.root / "track_a.wav"
        wav_b = self.root / "track_b.wav"
        pcm_a, pcm_b = _make_fake_cd_track_pcms((2, 2))
        _write_stereo_cd_wav(wav_a, pcm_a)
        _write_stereo_cd_wav(wav_b, pcm_b)
        single_page.source.setText(str(wav_a))
        single_page.manual_search_toggle.setChecked(True)
        single_page.manual_search.query_edit.setText("Broken Art Track")

        broken_art_cand = [
            {
                "source": "iTunes",
                "artist": "Preview Fail Artist",
                "title": "Preview Fail Title",
                "album": "Preview Fail Album",
                "year": "2023",
                "art_urls": ["https://is1-ssl.mzstatic.com/image/thumb/broken.jpg"],
                "art_bytes": b"",
                "tracks": [],
            }
        ]
        with patch("media_pages.search_online_metadata", return_value=broken_art_cand), \
             patch("media_pages.fetch_manual_result_artwork", side_effect=OSError("HTTP 404 Not Found")):
            single_page.manual_search.run_search()
            self._wait_jobs()
            self.errors.clear()
            statuses.clear()
            # Selecting row 0 triggers ManualArtPreview which fails with HTTP 404
            single_page.manual_search.results_list.setCurrentRow(0)
            self._wait_jobs()
            self.assertTrue(any("Cover art preview failed (HTTP 404 Not Found)" in s for s in statuses))

            # Clicking Apply selected result must explicitly notify job_failed + status (not silently apply cached b'')
            call_order: list[str] = []
            orig_job_failed = self.window.media.job_failed
            orig_apply = single_page.manual_search._on_apply
            with patch.object(
                self.window.media,
                "job_failed",
                side_effect=lambda msg: (call_order.append("job_failed"), orig_job_failed(msg)),
            ), patch.object(
                single_page.manual_search,
                "_on_apply",
                side_effect=lambda cand, art: (call_order.append("on_apply"), orig_apply(cand, art)),
            ):
                single_page.manual_search.apply_selected()
                self._wait_jobs()

            self.assertEqual(call_order, ["job_failed", "on_apply"])
            self.assertTrue(any("HTTP 404 Not Found" in err for err in self.errors))
            self.assertTrue(any("applied text metadata without online cover art" in s for s in statuses))
            self.assertEqual(single_page.title_entry.text(), "Preview Fail Title")
            self.assertIsNone(single_page.lookup_artwork)

        # 2) Changing source clears stale candidates AND changing source/disc during in-flight apply_selected art fetch blocks stale apply
        single_page.source.setText(str(wav_b))
        self.assertEqual(single_page.manual_search.candidates, [])
        self.assertEqual(single_page.manual_search.results_list.count(), 0)

        single_page.title_entry.setText("Keep Track B Title")
        with patch("media_pages.search_online_metadata", return_value=broken_art_cand):
            single_page.manual_search.run_search()
            self._wait_jobs()
        # Populate row selection without running preview yet by holding candidate un-fetched
        single_page.manual_search.candidates[0]["_art_fetched"] = False
        single_page.manual_search.candidates[0].pop("_art_error", None)
        with QSignalBlocker(single_page.manual_search.results_list):
            single_page.manual_search.results_list.setCurrentRow(0)

        art_started = threading.Event()
        release_art = threading.Event()

        def slow_art_fetch(*_a, **_kw):
            art_started.set()
            release_art.wait(timeout=5.0)
            return self.art_png

        self.errors.clear()
        with patch("media_pages.fetch_manual_result_artwork", side_effect=slow_art_fetch):
            single_page.manual_search.apply_selected()
            self.assertTrue(art_started.wait(timeout=3.0))
            # User changes source while artwork download is in flight
            single_page.source.setText(str(wav_a))
            release_art.set()
            self._wait_jobs()

        # Stale candidate was NOT applied to wav_a
        self.assertEqual(single_page.title_entry.text(), "Keep Track B Title")
        self.assertIsNone(single_page.lookup_artwork)
        self.assertTrue(any("Source or disc changed" in e for e in self.errors))

        # 2b) DiscPage TOC-signature context guard: disc change during in-flight apply_selected art fetch blocks stale apply
        disc_page = self.window.disc_page
        disc_page.drives.clear()
        disc_page.drives.addItem("ctx-cd0")
        toc_first = {
            "device": "ctx-cd0",
            "leadout_lba": 10,
            "ctdb_toc": "0:10",
            "tracks": [{"track": 1, "start_lba": 0, "sectors": 10, "duration": 1}],
        }
        toc_second = {
            "device": "ctx-cd0",
            "leadout_lba": 24,
            "ctdb_toc": "0:24",
            "tracks": [{"track": 1, "start_lba": 0, "sectors": 24, "duration": 1}],
        }
        disc_page.disc_loaded(toc_first)
        disc_page.manual_search_toggle.setChecked(True)
        disc_page.manual_search.query_edit.setText("First Disc Search")
        cd_cand = [
            {
                "source": "iTunes",
                "artist": "First Disc Artist",
                "album": "First Disc Album",
                "year": "2020",
                "art_urls": ["https://is1-ssl.mzstatic.com/image/thumb/first.jpg"],
                "art_bytes": b"",
                "tracks": [{"title": "First Disc Track"}],
            }
        ]
        with patch("media_pages.search_online_metadata", return_value=cd_cand):
            disc_page.manual_search.run_search()
            self._wait_jobs()
        disc_page.manual_search.candidates[0]["_art_fetched"] = False
        with QSignalBlocker(disc_page.manual_search.results_list):
            disc_page.manual_search.results_list.setCurrentRow(0)

        cd_art_started = threading.Event()
        release_cd_art = threading.Event()

        def slow_cd_art(*_a, **_kw):
            cd_art_started.set()
            release_cd_art.wait(timeout=5.0)
            return self.art_png

        self.errors.clear()
        with patch("media_pages.fetch_manual_result_artwork", side_effect=slow_cd_art):
            disc_page.manual_search.apply_selected()
            self.assertTrue(cd_art_started.wait(timeout=3.0))
            # Disc changes to toc_second while manual cover art download is in flight
            disc_page.disc_loaded(toc_second)
            self.assertEqual(disc_page.manual_search.candidates, [])
            release_cd_art.set()
            self._wait_jobs()

        self.assertIsNone(disc_page.disc_meta_result)
        self.assertEqual(disc_page.disc_artwork, b"")
        self.assertTrue(any("Source or disc changed" in e for e in self.errors))

        # 3) Disabling cd_auto_metadata_checkbox while AutoCdLookup is in flight prevents applying online metadata/art
        disc_page = self.window.disc_page
        disc_page.drives.clear()
        disc_page.drives.addItem("inflight-cd0")
        toc = {
            "device": "inflight-cd0",
            "leadout_lba": 4,
            "ctdb_toc": "0:4",
            "tracks": [{"track": 1, "start_lba": 0, "sectors": 4, "duration": 1}],
        }
        self.window.placeholder_toggles["cd_auto_load_var"].setChecked(True)
        self.window.cd_auto_metadata_checkbox.setChecked(True)
        self.window.clear_queue()

        lookup_started = threading.Event()
        release_lookup = threading.Event()

        def slow_cd_lookup(_tracks, _leadout):
            lookup_started.set()
            release_lookup.wait(timeout=5.0)
            return {
                "source": "MusicBrainz",
                "artist": "Late Auto Artist",
                "album": "Late Auto Album",
                "year": "2025",
                "tracks": [{"title": "Late Auto Track"}],
                "art_bytes": self.art_png,
            }

        with patch("media_pages.disc_presence", return_value="ready"), \
             patch("media_services.disc_presence", return_value="ready"), \
             patch.object(self.core, "read_cd_toc", return_value=toc), \
             patch.object(self.core, "fetch_cd_metadata_and_art_full", side_effect=slow_cd_lookup):
            disc_page.scan()
            deadline = time.monotonic() + 5.0
            while not lookup_started.is_set() and time.monotonic() < deadline:
                self.app.processEvents()
                time.sleep(0.01)
            self.assertTrue(lookup_started.is_set())
            # User disables automatic online CD metadata lookup while AutoCdLookup is in flight
            self.window.cd_auto_metadata_checkbox.setChecked(False)
            release_lookup.set()
            self._wait_jobs()

        self.assertIsNone(disc_page.disc_meta_result)
        self.assertEqual(disc_page.disc_artwork, b"")
        self.assertEqual(len(self.window.audio_queue.paths), 1)
        self.assertEqual(self.window.audio_queue.paths[0].title, "Track 01")
        self.assertEqual(self.window.audio_queue.paths[0].art_bytes, b"")
        self.assertEqual(self.window.media.playback_state, "stopped")


if __name__ == "__main__":
    unittest.main()
