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

PREVIEW_DIR = Path(__file__).resolve().parent
if str(PREVIEW_DIR) not in sys.path:
    sys.path.insert(0, str(PREVIEW_DIR))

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
    native_decode_7zlaf,
    native_encode_wav_to_7zlaf,
    native_read_media_tags,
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


def _make_valid_png_bytes() -> bytes:
    from PIL import Image

    im = Image.new("RGB", (48, 48), color=(32, 96, 192))
    out = io.BytesIO()
    im.save(out, format="PNG")
    return out.getvalue()


class NativeCMajorParityTests(unittest.TestCase):
    def test_native_version_and_v6_labels(self):
        self.assertIn("c-major", native_version())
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
        repo_root = PREVIEW_DIR.parent
        bundled_ff_dir = repo_root / "windows" / "dist" / "7ZLAF Studio" / "_internal" / "bin"
        if (bundled_ff_dir / "ffmpeg.exe").is_file() and (bundled_ff_dir / "ffprobe.exe").is_file():
            ffmpeg = str(bundled_ff_dir / "ffmpeg.exe")
            ffprobe = str(bundled_ff_dir / "ffprobe.exe")
        else:
            ffmpeg = shutil.which("ffmpeg")
            ffprobe = shutil.which("ffprobe")
        if not ffmpeg or not ffprobe:
            drive_ff = Path(PREVIEW_DIR.anchor) / "ffmpeg" / "bin"
            if (drive_ff / "ffmpeg.exe").is_file():
                ffmpeg = str(drive_ff / "ffmpeg.exe")
                ffprobe = str(drive_ff / "ffprobe.exe")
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

        repo_root = PREVIEW_DIR.parent
        bundled_ff = repo_root / "windows" / "dist" / "7ZLAF Studio" / "_internal" / "bin" / "ffmpeg.exe"
        ffmpeg = str(bundled_ff) if bundled_ff.is_file() else shutil.which("ffmpeg")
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


if __name__ == "__main__":
    unittest.main()
