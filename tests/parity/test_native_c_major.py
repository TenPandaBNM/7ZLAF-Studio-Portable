"""Bidirectional cross-language parity & FFmpeg-verified tagger tests for 7ZLAF-in-C-Major."""

from __future__ import annotations

import hashlib
import io
import json
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import wave

PARITY_DIR = Path(__file__).resolve().parent
REPO_ROOT = PARITY_DIR.parent.parent
PREVIEW_DIR = REPO_ROOT / "legacy" / "python_qt_preview"
for _p in (str(PARITY_DIR), str(PREVIEW_DIR)):
    if _p not in sys.path:
        sys.path.insert(0, _p)

try:
    import PySide6.QtCore  # noqa: F401
except ModuleNotFoundError:
    import types

    class _StubSignal:
        def __init__(self, *_args, **_kwargs):
            pass

    class _StubQThread:
        pass

    _pyside6 = types.ModuleType("PySide6")
    _qtcore = types.ModuleType("PySide6.QtCore")
    _qtcore.QThread = _StubQThread
    _qtcore.Signal = _StubSignal
    _pyside6.QtCore = _qtcore
    sys.modules["PySide6"] = _pyside6
    sys.modules["PySide6.QtCore"] = _qtcore

try:
    import sounddevice  # noqa: F401
except (ModuleNotFoundError, OSError):
    import types

    sys.modules["sounddevice"] = types.ModuleType("sounddevice")

try:
    import tkinter  # noqa: F401
except ModuleNotFoundError:
    import types

    _tk = types.ModuleType("tkinter")
    for _sub in ("filedialog", "messagebox", "simpledialog", "ttk"):
        _mod = types.ModuleType(f"tkinter.{_sub}")
        setattr(_tk, _sub, _mod)
        sys.modules[f"tkinter.{_sub}"] = _mod
    for _cls in ("Tk", "Toplevel", "Frame", "Canvas", "StringVar", "BooleanVar", "IntVar", "DoubleVar"):
        setattr(_tk, _cls, type(_cls, (), {}))
    sys.modules["tkinter"] = _tk

from low_end_encoder import (
    ENCODER_BACKEND_CLASSIC,
    ENCODER_BACKEND_V6_EXPERIMENTAL,
    ENCODER_BACKEND_V6_HIGH,
    ENCODER_BACKEND_V6_POTATO,
    ENCODER_BACKEND_V6_STANDARD,
    encode_audio_to_7zlaf_v5_low_end,
)
from media_services import classic_core
from native_core import (
    NativeZlafError,
    native_cd_assemble_sector_c2,
    native_cd_compute_musicbrainz_discid,
    native_cd_list_drives,
    native_collect_system_info,
    native_compute_benchmark_score,
    native_decode_7zlaf,
    native_decode_any_audio_file,
    native_encode_wav_to_7zlaf,
    native_list_audio_output_devices,
    native_read_media_tags,
    native_run_encoder_benchmark,
    native_stage_bitperfect_pcm,
    native_version,
    native_write_media_tags,
    resolve_native_worker_budget,
)


def _make_wav_file(path: Path, *, frames: int = 24000, channels: int = 2, sampwidth: int = 2, rate: int = 44100) -> bytes:
    buf = bytearray()
    for t in range(frames):
        sec = t / rate
        amp = 0.30 if t < frames // 2 else 0.80
        sig_l = amp * (0.65 * math.sin(2.0 * math.pi * 440.0 * sec) + 0.20 * math.sin(2.0 * math.pi * 1108.73 * sec))
        sig_r = amp * (0.60 * math.sin(2.0 * math.pi * 440.0 * sec) + 0.15 * math.cos(2.0 * math.pi * 659.25 * sec))
        for c in range(channels):
            s = sig_l if c == 0 else sig_r
            if sampwidth == 2:
                v = max(-32768, min(32767, int(round(s * 28000.0))))
                buf.extend(struct.pack("<h", v))
            elif sampwidth == 3:
                v = max(-8388608, min(8388607, int(round(s * 7000000.0))))
                if v < 0:
                    v += 1 << 24
                buf.extend((v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF))
    pcm = bytes(buf)
    with wave.open(str(path), "wb") as wf:
        wf.setnchannels(channels)
        wf.setsampwidth(sampwidth)
        wf.setframerate(rate)
        wf.writeframes(pcm)
    return pcm


def _find_ffmpeg_binary(name: str) -> str | None:
    found = shutil.which(name)
    if found:
        return found
    exe = f"{name}.exe" if os.name == "nt" else name
    candidates = [Path(REPO_ROOT.anchor) / "ffmpeg" / "bin" / exe] if REPO_ROOT.anchor else []
    if os.name == "nt":
        candidates.extend([Path(r"F:\ffmpeg\bin") / exe, Path(r"C:\ffmpeg\bin") / exe])
    for cand in candidates:
        if cand.is_file():
            return str(cand)
    return None


def _make_valid_png_bytes() -> bytes:
    from PIL import Image

    im = Image.new("RGB", (48, 48), color=(32, 96, 192))
    out = io.BytesIO()
    im.save(out, format="PNG")
    return out.getvalue()


class NativeCMajorParityTests(unittest.TestCase):
    def test_native_version_and_v6_labels(self):
        self.assertEqual(native_version(), "0.0.6.1-beta5")
        expected = {
            ENCODER_BACKEND_V6_STANDARD: "V6 - Standard (8 Threads mode)",
            ENCODER_BACKEND_V6_POTATO: "V6 - Potato (1 Thread Mode)",
            ENCODER_BACKEND_V6_HIGH: "V6 - High (1/2 CPU Mode)",
            ENCODER_BACKEND_V6_EXPERIMENTAL: "V6 - Experimental (ALL THE THREADS)",
            ENCODER_BACKEND_CLASSIC: "Standard v5 (multi-core)",
        }
        for bid, label in expected.items():
            budget = resolve_native_worker_budget(
                bid,
                hwi_logical_cpus=16,
                affinity_cpus=16,
                avail_memory_bytes=16 * 1024**3,
                total_memory_bytes=32 * 1024**3,
            )
            self.assertEqual(budget["mode_label"], label)

    def test_cpp_encoded_7zlaf_decodes_bit_exact_in_python_core(self):
        """Files encoded by C++23 7zlaf_core must decode bit-exact in Python classic_core."""
        core = classic_core()
        art = _make_valid_png_bytes()

        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            wav16 = tdir / "src16.wav"
            pcm16 = _make_wav_file(wav16, frames=20000, channels=2, sampwidth=2, rate=44100)
            sha16 = hashlib.sha256(pcm16).hexdigest()

            for backend in (
                ENCODER_BACKEND_V6_POTATO,
                ENCODER_BACKEND_V6_STANDARD,
                ENCODER_BACKEND_V6_HIGH,
                ENCODER_BACKEND_V6_EXPERIMENTAL,
            ):
                out_z = tdir / f"cpp_{backend}.7zlaf"
                stats = native_encode_wav_to_7zlaf(
                    wav16,
                    out_z,
                    backend=backend,
                    tags={"title": f"C++ {backend}", "artist": "7ZLAF Native", "album": "C Major", "year": "2026"},
                    artwork_bytes=art,
                )
                self.assertTrue(stats["lossless_ok"])
                self.assertEqual(stats["pcm_sha256"], sha16)

                py_meta, py_pcm = core.decode_7zlaf(str(out_z))
                self.assertEqual(hashlib.sha256(py_pcm).hexdigest(), sha16)
                self.assertEqual(py_meta["tags"]["title"], f"C++ {backend}")
                self.assertEqual(py_meta["tags"]["encoder_generation"], "V6")
                self.assertEqual(py_meta["tags"]["encoder_backend"], backend)

            # Also verify 24-bit 96 kHz stereo C++ -> Python round-trip
            wav24 = tdir / "src24.wav"
            pcm24 = _make_wav_file(wav24, frames=16384, channels=2, sampwidth=3, rate=96000)
            sha24 = hashlib.sha256(pcm24).hexdigest()
            out24 = tdir / "cpp_24bit.7zlaf"
            native_encode_wav_to_7zlaf(wav24, out24, backend=ENCODER_BACKEND_V6_STANDARD)
            _, py_pcm24 = core.decode_7zlaf(str(out24))
            self.assertEqual(hashlib.sha256(py_pcm24).hexdigest(), sha24)

    def test_python_encoded_7zlaf_decodes_bit_exact_in_cpp_core(self):
        """Files encoded by Python low_end_encoder.py must decode bit-exact in C++23 7zlaf_core."""
        core = classic_core()
        art = _make_valid_png_bytes()

        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            wav_p = tdir / "py_src.wav"
            pcm = _make_wav_file(wav_p, frames=18000, channels=2, sampwidth=2, rate=44100)
            sha = hashlib.sha256(pcm).hexdigest()

            py_out = tdir / "py_encoded.7zlaf"
            encode_audio_to_7zlaf_v5_low_end(
                core,
                str(wav_p),
                str(py_out),
                "Fast",
                tags={"title": "From Python", "artist": "Py Encoder", "year": "2026"},
                art_bytes=art,
                backend=ENCODER_BACKEND_V6_POTATO,
            )

            from PIL import Image

            cpp_meta, cpp_pcm = native_decode_7zlaf(py_out, n_threads=4)
            self.assertEqual(cpp_meta["pcm_sha256"], sha)
            self.assertEqual(cpp_pcm, pcm)
            self.assertEqual(cpp_meta["encoder_generation"], "V6")
            self.assertEqual(cpp_meta["encoder_backend"], ENCODER_BACKEND_V6_POTATO)
            self.assertEqual(cpp_meta["tags"]["title"], "From Python")
            with Image.open(io.BytesIO(cpp_meta["art_bytes"])) as got_im, Image.open(io.BytesIO(art)) as exp_im:
                self.assertEqual(got_im.size, exp_im.size)
                self.assertEqual(got_im.convert("RGB").tobytes(), exp_im.convert("RGB").tobytes())

    def test_first_party_cpp_tagger_verified_by_ffmpeg_across_real_containers(self):
        """Real ffmpeg-generated FLAC/MP3/M4A/OGG/OPUS/WAV files tagged by C++ must validate cleanly in ffprobe/ffmpeg."""
        ffmpeg = _find_ffmpeg_binary("ffmpeg")
        ffprobe = _find_ffmpeg_binary("ffprobe")
        if not ffmpeg or not ffprobe:
            self.skipTest("ffmpeg/ffprobe not on PATH")

        art = _make_valid_png_bytes()
        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            src_wav = tdir / "base.wav"
            _make_wav_file(src_wav, frames=22050, channels=2, sampwidth=2, rate=44100)

            targets = [
                ("track.flac", ["-c:a", "flac"]),
                ("track.mp3", ["-c:a", "libmp3lame", "-b:a", "128k"]),
                ("track.m4a", ["-c:a", "aac", "-b:a", "128k"]),
                ("track.ogg", ["-c:a", "libvorbis", "-q:a", "3"]),
                ("track.opus", ["-c:a", "libopus", "-b:a", "96k"]),
                ("track.wav", ["-c:a", "pcm_s16le"]),
            ]

            for fname, codec_args in targets:
                fpath = tdir / fname
                subprocess.run(
                    [ffmpeg, "-y", "-v", "error", "-i", str(src_wav), *codec_args, str(fpath)],
                    check=True,
                )

                native_write_media_tags(
                    fpath,
                    tags={
                        "title": f"C++ Tagged {fname}",
                        "artist": "7ZLAF Native Artist",
                        "album": "7ZLAF in C Major",
                        "year": "2026",
                        "genre": "Lossless",
                        "tracknumber": "3",
                    },
                    artwork_bytes=art,
                )

                # 1. Read back with C++ first-party tagger
                rd = native_read_media_tags(fpath)
                self.assertEqual(rd["tags"]["title"], f"C++ Tagged {fname}", fname)
                self.assertEqual(rd["tags"]["artist"], "7ZLAF Native Artist", fname)
                self.assertEqual(rd["tags"]["album"], "7ZLAF in C Major", fname)
                self.assertEqual(rd["tags"]["year"], "2026", fname)
                self.assertEqual(rd["artwork"], art, fname)

                # 2. Validate container & audio decode integrity via independent ffmpeg + ffprobe!
                subprocess.run(
                    [ffmpeg, "-v", "error", "-i", str(fpath), "-f", "null", "-"],
                    check=True,
                )
                probe_res = subprocess.run(
                    [ffprobe, "-v", "error", "-print_format", "json", "-show_format", "-show_streams", str(fpath)],
                    capture_output=True,
                    text=True,
                    check=True,
                )
                probe_doc = json.loads(probe_res.stdout)
                merged_probe_tags = {
                    k.lower(): str(v) for k, v in (probe_doc.get("format", {}).get("tags") or {}).items()
                }
                for st in probe_doc.get("streams", []):
                    for k, v in (st.get("tags") or {}).items():
                        merged_probe_tags.setdefault(k.lower(), str(v))
                self.assertEqual(merged_probe_tags.get("title"), f"C++ Tagged {fname}", fname)
                self.assertEqual(merged_probe_tags.get("artist"), "7ZLAF Native Artist", fname)

    def test_desktop_core_operates_with_mutagen_disabled(self):
        """Desktop classic_core must read and write FLAC/MP3/M4A/OGG/OPUS tags via C++23 when HAS_MUTAGEN=False."""
        core = classic_core()
        self.assertIsNotNone(core._FAST_LIB)
        self.assertTrue(getattr(core._FAST_LIB, "_has_native_tagger", False))

        drive_ff = Path(REPO_ROOT.anchor) / "ffmpeg" / "bin" / "ffmpeg.exe"
        ffmpeg = shutil.which("ffmpeg") or (str(drive_ff) if drive_ff.is_file() else None)
        if not ffmpeg:
            self.skipTest("ffmpeg unavailable")

        art = _make_valid_png_bytes()
        with tempfile.TemporaryDirectory() as tmp:
            tdir = Path(tmp)
            src_wav = tdir / "base.wav"
            _make_wav_file(src_wav, frames=11025, channels=2, sampwidth=2, rate=44100)
            flac_p = tdir / "no_mutagen.flac"
            subprocess.run([ffmpeg, "-y", "-v", "error", "-i", str(src_wav), "-c:a", "flac", str(flac_p)], check=True)

            old_flag = core.HAS_MUTAGEN
            try:
                core.HAS_MUTAGEN = False
                status = core.write_tags_art_to_file(
                    str(flac_p),
                    {"title": "Zero Mutagen FLAC", "artist": "C++23 Engine", "album": "C Major", "year": "2026"},
                    art,
                )
                self.assertIn("native C++23", status)
                tags, got_art, got_src = core.extract_any_metadata_and_art(str(flac_p))
                self.assertEqual(tags["title"], "Zero Mutagen FLAC")
                self.assertEqual(tags["artist"], "C++23 Engine")
                self.assertEqual(tags["album"], "C Major")
                self.assertEqual(tags["year"], "2026")
                self.assertEqual(got_art, art)
                self.assertEqual(got_src, "Embedded FLAC")
            finally:
                core.HAS_MUTAGEN = old_flag

    def test_phase2_cpp_fft_spectrum_matches_numpy_and_runs_without_numpy(self):
        """C++23 Cooley-Tukey/Bluestein FFT spectrum must match NumPy rfft and run when np=None."""
        import numpy as np
        import audio_spectrum

        self.assertTrue(audio_spectrum._HAS_NATIVE_SPECTRUM)

        def numpy_ref_db(arr: np.ndarray, sr: int, floor_db: float = -72.0) -> np.ndarray:
            arr64 = np.asarray(arr, dtype=np.float64)
            if arr64.ndim == 1:
                arr64 = arr64[:, None]
            arr64 = np.where(np.isfinite(arr64), arr64, 0.0)
            n_frames = len(arr64)
            win = np.hanning(n_frames)
            edges = np.geomspace(20.0, min(20000.0, sr / 2.0), 16)
            centered = arr64 - arr64.mean(axis=0)
            amp = np.abs(np.fft.rfft(centered * win[:, None], axis=0)) * (2.0 / win.sum())
            magnitudes = amp.max(axis=1)
            magnitudes[0] = 0.0
            n_bins = n_frames // 2 + 1
            min_power = 10.0 ** (floor_db / 10.0)
            out = np.full(15, floor_db, dtype=np.float64)
            for b in range(15):
                k_lo = max(1.0, float(edges[b]) * n_frames / float(sr))
                k_hi = min(n_frames / 2.0, float(edges[b + 1]) * n_frames / float(sr))
                if k_hi <= k_lo:
                    continue
                span = k_hi - k_lo
                if span < 1.0:
                    k_c = 0.5 * (k_lo + k_hi)
                    k0 = int(max(1.0, math.floor(k_c)))
                    k1 = min(k0 + 1, n_bins - 1)
                    frac = k_c - k0
                    p0 = float(magnitudes[k0] ** 2) if 0 < k0 < n_bins else 0.0
                    p1 = float(magnitudes[k1] ** 2) if 0 < k1 < n_bins else 0.0
                    band_power = (1.0 - frac) * p0 + frac * p1
                else:
                    k_lo_i = int(math.floor(k_lo))
                    k_hi_i = int(math.floor(k_hi))
                    w_lo = 1.0 - (k_lo - k_lo_i)
                    w_hi = k_hi - k_hi_i
                    band_power = w_lo * (float(magnitudes[k_lo_i] ** 2) if 0 < k_lo_i < n_bins else 0.0)
                    if k_lo_i + 1 < min(k_hi_i, n_bins):
                        band_power += float(np.sum(magnitudes[k_lo_i + 1 : min(k_hi_i, n_bins)] ** 2))
                    if 0 < k_hi_i < n_bins:
                        band_power += w_hi * float(magnitudes[k_hi_i] ** 2)
                    band_power /= span
                out[b] = float(np.clip(10.0 * math.log10(max(band_power, min_power)), floor_db, 0.0))
            return out

        for frames, sr in ((4096, 44100), (3000, 48000), (4099, 96000)):
            t = np.arange(frames, dtype=np.float32) / float(sr)
            left = 0.55 * np.sin(2.0 * np.pi * 440.0 * t) + 0.25 * np.sin(2.0 * np.pi * 6400.0 * t)
            right = -left + 0.10 * np.cos(2.0 * np.pi * 120.0 * t)
            stereo = np.column_stack((left, right)).astype(np.float32)

            got = audio_spectrum.spectrum_db(stereo, sr)
            ref = numpy_ref_db(stereo, sr)
            np.testing.assert_allclose(got, ref, atol=2e-4, err_msg=f"Mismatch at frames={frames}, sr={sr}")

        # Verify pure-Python list input works when audio_spectrum.np is None (zero NumPy runtime dependency!)
        saved_np = audio_spectrum.np
        try:
            audio_spectrum.np = None
            py_samples = [
                [0.5 * math.sin(2.0 * math.pi * 1000.0 * i / 48000.0), -0.5 * math.sin(2.0 * math.pi * 1000.0 * i / 48000.0)]
                for i in range(1024)
            ]
            levels = audio_spectrum.spectrum_levels(py_samples, 48000)
            self.assertEqual(len(levels), 15)
            self.assertGreater(max(levels), 70.0)
        finally:
            audio_spectrum.np = saved_np

    def test_phase2_cpp_cd_musicbrainz_discid_and_c2_stitching_match_python(self):
        """C++23 MusicBrainz SHA-1 DiscID and hardware C2 sector stitching must match Python classic_core."""
        core = classic_core()

        cases = [
            (1, 1, 21000, {1: 0}),
            (1, 12, 234567, {i: (i - 1) * 18450 for i in range(1, 13)}),
            (1, 99, 330000, {i: (i - 1) * 3200 for i in range(1, 100)}),
        ]
        for first_t, last_t, leadout, offsets in cases:
            py_id = core._orig_compute_musicbrainz_discid(first_t, last_t, leadout, offsets)
            cpp_id = native_cd_compute_musicbrainz_discid(first_t, last_t, leadout, offsets)
            self.assertEqual(cpp_id, py_id)

        # Compare C2 clean-byte stitching + int16 consensus fallback byte-for-byte
        clean = bytes(((i * 97 + 29) & 0xFF) for i in range(2352))
        p0, p1, p2 = bytearray(clean), bytearray(clean), bytearray(clean)
        c0, c1, c2 = bytearray(294), bytearray(294), bytearray(294)

        def flag(mask: bytearray, idx: int) -> None:
            mask[idx >> 3] |= (0x80 >> (idx & 7))

        for b in range(0, 900):
            p0[b] ^= 0xE7
            flag(c0, b)
        for b in range(800, 1700):
            p1[b] ^= 0x9B
            flag(c1, b)
        for b in range(1600, 2352):
            p2[b] ^= 0x3D
            flag(c2, b)

        # Also poison bytes 50..51 across all 3 C2 masks while keeping p1 & p2 matching clean
        for b in (50, 51):
            p1[b] = clean[b]
            p2[b] = clean[b]
            for m in (c0, c1, c2):
                flag(m, b)

        reads = [(bytes(p0), bytes(c0)), (bytes(p1), bytes(c1)), (bytes(p2), bytes(c2))]
        py_sec, py_unres, py_stitch = core._assemble_sector_with_c2(reads)
        cpp_sec, cpp_unres, cpp_stitch = native_cd_assemble_sector_c2(reads)
        self.assertEqual(cpp_unres, py_unres)
        self.assertEqual(cpp_stitch, py_stitch)
        self.assertEqual(cpp_sec, py_sec)
        self.assertEqual(cpp_sec, clean)

    def test_phase2_cpp_bitperfect_staging_and_audio_cd_enumeration(self):
        """C++23 bit-perfect PCM staging and WASAPI/CD hardware enumeration execute cleanly."""
        # 8-bit signed -> 16-bit LE left-shift parity with windows_media_integration
        raw8 = bytes([0x80, 0xFF, 0x00, 0x7F])  # -128, -1, 0, +127
        staged16 = native_stage_bitperfect_pcm(raw8, 2, 2, 1, 2, 2, 16)
        self.assertEqual(staged16, struct.pack("<hhhh", -128 << 8, -1 << 8, 0, 127 << 8))

        # Reject lossy 24-bit -> 16-bit truncation
        with self.assertRaises(NativeZlafError):
            native_stage_bitperfect_pcm(b"\x11\x22\x33\x44\x55\x66", 1, 2, 3, 2, 2, 16)

        devices = native_list_audio_output_devices()
        self.assertIsInstance(devices, list)
        for d in devices:
            self.assertTrue(d["hw_id"])
            self.assertTrue(d["name"])
            if sys.platform == "win32":
                self.assertTrue(d["is_wasapi"])

        drives = native_cd_list_drives()
        self.assertIsInstance(drives, list)

    def test_phase3_hwinfo_media_foundation_decode_and_benchmark_parity(self):
        """Phase 3 in-process lfreist/hwinfo, Media Foundation FLAC/MP3 decode, and 1-10 benchmark math match Python."""
        from encoder_benchmark import compute_encoder_benchmark_score

        # 1. In-process lfreist/hwinfo report & auto HWI worker budget
        hw_report = native_collect_system_info()
        self.assertIn("7ZLAF Studio Native C++23", hw_report)
        self.assertIn("RAM:", hw_report)
        if sys.platform == "win32":
            self.assertIn("lfreist/hwinfo", hw_report)
            self.assertIn("GPU:", hw_report)
            auto_budget = resolve_native_worker_budget(ENCODER_BACKEND_V6_HIGH)
            self.assertEqual(auto_budget["logical_source"], "hwi")

        # 2. Exact numerical equivalence of 1-10 deterministic benchmark curves across varied throughput/gain vectors
        vectors = [
            (2_500_000, 1_750_000, 2_499_956, 0.35, True),
            (5_000_000, 4_200_000, 4_999_956, 6.20, True),
            (10_000_000, 5_100_000, 9_999_956, 0.12, True),
            (2_500_000, 1_750_000, 2_499_956, 0.35, False),
        ]
        for inp, outp, pcmp, elapsed, ok in vectors:
            py_s = compute_encoder_benchmark_score(
                input_bytes=inp, output_bytes=outp, pcm_bytes=pcmp, elapsed_seconds=elapsed, lossless_verified=ok
            )
            cpp_s = native_compute_benchmark_score(
                input_bytes=inp, output_bytes=outp, pcm_bytes=pcmp, elapsed_seconds=elapsed, lossless_verified=ok
            )
            if not ok:
                self.assertIsNone(py_s.score)
                self.assertIsNone(cpp_s["score"])
            else:
                self.assertAlmostEqual(cpp_s["score"], py_s.score, places=9)
                self.assertAlmostEqual(cpp_s["score_unrounded"], py_s.score_unrounded, places=9)
                self.assertAlmostEqual(cpp_s["speed_subscore"], py_s.speed_subscore_0_to_1, places=9)
                self.assertAlmostEqual(cpp_s["compression_subscore"], py_s.compression_subscore_0_to_1, places=9)

        # 3. End-to-end C++23 synthetic benchmark + standalone 7ZLAF-Studio.exe --self-test
        bench = native_run_encoder_benchmark(backend=ENCODER_BACKEND_V6_STANDARD)
        self.assertTrue(bench["passed"])
        self.assertTrue(bench["lossless_verified"])
        self.assertEqual(bench["pcm_sha256"], bench["decoded_pcm_sha256"])
        self.assertGreaterEqual(bench["score"], 1.0)
        self.assertLessEqual(bench["score"], 10.0)

        # 4. Windows Media Foundation lossless FLAC decode bit-exactness (zero FFmpeg needed at runtime!)
        if sys.platform == "win32":
            repo_root = REPO_ROOT
            ffmpeg = _find_ffmpeg_binary("ffmpeg")
            if ffmpeg:
                with tempfile.TemporaryDirectory() as tmp:
                    tdir = Path(tmp)
                    wav_p = tdir / "mf_src.wav"
                    pcm_orig = _make_wav_file(wav_p, frames=12000, channels=2, sampwidth=2, rate=44100)
                    flac_p = tdir / "mf_lossless.flac"
                    subprocess.run([ffmpeg, "-y", "-v", "error", "-i", str(wav_p), "-c:a", "flac", str(flac_p)], check=True)
                    native_write_media_tags(flac_p, tags={"title": "MF Native FLAC", "artist": "C++23"})

                    meta_mf, pcm_mf = native_decode_any_audio_file(flac_p)
                    self.assertEqual(meta_mf["sample_rate"], 44100)
                    self.assertEqual(meta_mf["channels"], 2)
                    self.assertEqual(pcm_mf, pcm_orig)
                    self.assertEqual(meta_mf["tags"]["title"], "MF Native FLAC")

            gui_exe = repo_root / "build" / "7ZLAF-Studio.exe"
            if not gui_exe.is_file():
                gui_exe = repo_root / "build" / "Release" / "7ZLAF-Studio.exe"
            if gui_exe.is_file():
                gui_res = subprocess.run([str(gui_exe), "--self-test"], capture_output=True, timeout=15)
                self.assertEqual(gui_res.returncode, 0, f"7ZLAF-Studio.exe --self-test failed with {gui_res.returncode}")


if __name__ == "__main__":
    unittest.main()
